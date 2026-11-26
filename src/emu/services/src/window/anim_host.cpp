/*
 * Copyright (c) 2026 EKA2L1 Team.
 *
 * This file is part of EKA2L1 project.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

#include <services/window/anim_host.h>
#include <services/window/window.h>

#include <algorithm>

#include <common/cvt.h>
#include <common/fileutils.h>
#include <common/log.h>
#include <common/path.h>

#include <kernel/kernel.h>
#include <kernel/process.h>
#include <system/epoc.h>
#include <utils/err.h>
#include <vfs/vfs.h>

namespace eka2l1 {
    static const char *BUNDLED_PROGRAM_FOLDER = ".//patch//";
    static const char16_t *BUNDLED_PROGRAM_GUEST_FOLDER = u"C:\\sys\\bin\\";
    static const char *ANIM_HOST_BINARY_NAME = "ekaanimhost.exe";

    kernel::process *start_bundled_guest_program(system *sys, const std::string &name, const std::u16string &arguments) {
        kernel_system *kern = sys->get_kernel_system();
        io_system *io = sys->get_io_system();

        const host_path source = eka2l1::add_path(runtime_resource_path(host_path{ BUNDLED_PROGRAM_FOLDER }), name);

        if (!common::exists(source)) {
            LOG_ERROR(SERVICE_WINDOW, "The bundled guest program {} is missing", source.utf8());
            return nullptr;
        }

        const guest_path guest_binary(std::u16string(BUNDLED_PROGRAM_GUEST_FOLDER) + common::utf8_to_ucs2(name));
        const std::optional<host_path> destination = io->get_raw_path(guest_binary);

        if (!destination) {
            LOG_ERROR(SERVICE_WINDOW, "No place on the guest drive for the bundled program {}", name);
            return nullptr;
        }

        common::create_directories(eka2l1::file_directory(*destination));

        if (!common::copy_file(source, *destination, true)) {
            LOG_ERROR(SERVICE_WINDOW, "Copying the bundled program to {} failed", destination->utf8());
            return nullptr;
        }

        process_ptr program = kern->spawn_new_process(guest_binary, arguments);

        if (!program || !program->run()) {
            LOG_ERROR(SERVICE_WINDOW, "The bundled guest program {} did not start", name);
            return nullptr;
        }

        return program;
    }

    std::string get_anim_host_server_name() {
        return "!EkaAnimHost";
    }

    anim_host_session::anim_host_session(service::typical_server *svr, kernel::uid client_ss_uid, epoc::version client_ver)
        : service::typical_session(svr, client_ss_uid, client_ver) {
    }

    anim_host_session::~anim_host_session() {
        server<anim_host_server>()->host_disconnected();
    }

    void anim_host_session::fetch(service::ipc_context *ctx) {
        anim_host_server *host = server<anim_host_server>();

        switch (ctx->msg->function) {
        case epoc::anim_host_next:
            host->next(ctx);
            break;

        case epoc::anim_host_reply:
            host->reply(ctx);
            break;

        case epoc::anim_host_raw_event_interest:
            host->raw_event_interest(ctx);
            break;

        case epoc::anim_host_post_raw_event:
            host->post_raw_event(ctx);
            break;

        case epoc::anim_host_post_key_event:
            host->post_key_event(ctx);
            break;

        case epoc::anim_host_log:
            host->log(ctx);
            break;

        default:
            LOG_ERROR(SERVICE_WINDOW, "Unknown ANIM host function {}", ctx->msg->function);
            ctx->complete(epoc::error_not_supported);
            break;
        }
    }

    anim_host_server::anim_host_server(system *sys)
        : service::typical_server(sys, get_anim_host_server_name()) {
    }

    void anim_host_server::connect(service::ipc_context &ctx) {
        create_session<anim_host_session>(&ctx);
        ctx.complete(epoc::error_none);
    }

    window_server *anim_host_server::winserv() {
        kernel_system *kern = sys->get_kernel_system();
        return reinterpret_cast<window_server *>(kern->get_by_name<service::server>(
            get_winserv_name_by_epocver(kern->get_epoc_version())));
    }

    bool anim_host_server::start() {
        if (started_) {
            return !unavailable_;
        }

        started_ = true;
        unavailable_ = true;

        if (!start_bundled_guest_program(sys, ANIM_HOST_BINARY_NAME)) {
            LOG_ERROR(SERVICE_WINDOW, "ANIM DLLs cannot run without their host process");
            return false;
        }

        LOG_INFO(SERVICE_WINDOW, "Started the ANIM DLL host process");
        unavailable_ = false;

        return true;
    }

    void anim_host_server::submit(epoc::anim_host_request request) {
        std::int32_t refusal = epoc::error_none;

        if (!start()) {
            refusal = epoc::error_not_supported;
        } else if (request.data_.size() > epoc::ANIM_HOST_MAX_DATA) {
            refusal = epoc::error_too_big;
        }

        if (refusal != epoc::error_none) {
            if (request.done_) {
                request.done_(refusal, {});
            }

            return;
        }

        request.header_.serial_ = ++serial_;
        request.header_.data_length_ = static_cast<std::int32_t>(request.data_.size());

        if (request.header_.type_ != epoc::anim_host_request_raw_event) {
            std::string data_preview;
            for (std::size_t i = 0; i < std::min<std::size_t>(request.data_.size(), 32); i++) {
                data_preview += fmt::format("{:02x}", request.data_[i]);
            }

            LOG_TRACE(SERVICE_WINDOW, "ANIM host request {}: type {}, dll {}, anim {}, args {} {}, {} data byte(s) {}",
                request.header_.serial_, request.header_.type_, request.header_.dll_, request.header_.anim_,
                request.header_.arg0_, request.header_.arg1_, request.data_.size(), data_preview);
        }

        queue_.push_back(std::move(request));
        pump();
    }

    void anim_host_server::pump() {
        if (!waiting_ || in_flight_ || queue_.empty()) {
            return;
        }

        in_flight_ = std::move(queue_.front());
        queue_.pop_front();

        // Dropping this context releases the reference next() kept on the message.
        service::ipc_context ctx;
        ctx.sys = sys;
        ctx.msg = waiting_;
        waiting_ = nullptr;

        ctx.write_data_to_descriptor_argument<epoc::anim_host_request_header>(0, in_flight_->header_);
        ctx.write_data_to_descriptor_argument(1, in_flight_->data_.data(), static_cast<std::uint32_t>(in_flight_->data_.size()));
        ctx.complete(epoc::error_none);
    }

    void anim_host_server::fail_all(const std::int32_t reason) {
        std::deque<epoc::anim_host_request> abandoned;
        abandoned.swap(queue_);

        if (in_flight_) {
            abandoned.push_front(std::move(*in_flight_));
            in_flight_.reset();
        }

        for (auto &request : abandoned) {
            if (request.done_) {
                request.done_(reason, {});
            }
        }
    }

    void anim_host_server::host_disconnected() {
        if (unavailable_) {
            return;
        }

        LOG_ERROR(SERVICE_WINDOW, "The ANIM DLL host process went away, animations stop working");

        unavailable_ = true;
        raw_event_interest_ = 0;

        // The message died with the session, there is nothing left to release.
        waiting_ = nullptr;
        fail_all(epoc::error_server_terminated);
    }

    void anim_host_server::next(service::ipc_context *ctx) {
        if (waiting_) {
            ctx->complete(epoc::error_in_use);
            return;
        }

        // Answered from pump(), once there is a request to hand out.
        ctx->auto_deref = false;
        waiting_ = ctx->msg;

        pump();
    }

    void anim_host_server::reply(service::ipc_context *ctx) {
        const std::int32_t serial = ctx->get_argument_value<std::int32_t>(0).value_or(0);
        const std::int32_t result = ctx->get_argument_value<std::int32_t>(1).value_or(0);

        if (!in_flight_ || (in_flight_->header_.serial_ != serial)) {
            LOG_ERROR(SERVICE_WINDOW, "ANIM host answered request {}, which is not the one in progress", serial);
            ctx->complete(epoc::error_argument);
            return;
        }

        std::vector<std::uint8_t> reply_data;
        if (const std::uint8_t *data = ctx->get_descriptor_argument_ptr(2)) {
            reply_data.assign(data, data + ctx->get_argument_data_size(2));
        }

        epoc::anim_host_request finished = std::move(*in_flight_);
        in_flight_.reset();

        ctx->complete(epoc::error_none);

        if (finished.done_) {
            finished.done_(result, reply_data);
        }
    }

    void anim_host_server::raw_event_interest(service::ipc_context *ctx) {
        raw_event_interest_ = ctx->get_argument_value<std::int32_t>(0).value_or(0);
        LOG_TRACE(SERVICE_WINDOW, "{} hosted animation(s) now filter raw input", raw_event_interest_);

        ctx->complete(epoc::error_none);
    }

    void anim_host_server::post_raw_event(service::ipc_context *ctx) {
        const std::int32_t type = ctx->get_argument_value<std::int32_t>(0).value_or(0);
        const std::int32_t scancode = ctx->get_argument_value<std::int32_t>(1).value_or(0);

        LOG_TRACE(SERVICE_WINDOW, "Hosted animation posted a raw event, type {} scan code 0x{:X}", type, scancode);

        if (window_server *ws = winserv()) {
            ws->deliver_posted_raw_event(type, scancode);
        }

        ctx->complete(epoc::error_none);
    }

    void anim_host_server::post_key_event(service::ipc_context *ctx) {
        epoc::key_event key;
        key.code = ctx->get_argument_value<std::uint32_t>(0).value_or(0);
        key.scancode = ctx->get_argument_value<std::int32_t>(1).value_or(0);
        key.modifiers = ctx->get_argument_value<std::uint32_t>(2).value_or(0);
        key.repeats = ctx->get_argument_value<std::int32_t>(3).value_or(0);

        LOG_TRACE(SERVICE_WINDOW, "Hosted animation posted a key event, code 0x{:X} scan code 0x{:X}", key.code, key.scancode);

        if (window_server *ws = winserv()) {
            ws->deliver_posted_key_event(key);
        }

        ctx->complete(epoc::error_none);
    }

    void anim_host_server::log(service::ipc_context *ctx) {
        if (const std::uint8_t *text = ctx->get_descriptor_argument_ptr(0)) {
            LOG_INFO(SERVICE_WINDOW, "ANIM host: {}", std::string(reinterpret_cast<const char *>(text), ctx->get_argument_data_size(0)));
        }

        ctx->complete(epoc::error_none);
    }
}
