/*
 * Copyright (c) 2019 EKA2L1 Team
 * 
 * This file is part of EKA2L1 project
 * (see bentokun.github.com/EKA2L1).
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
#include <services/window/classes/plugins/animdll.h>
#include <services/window/classes/winuser.h>
#include <services/window/window.h>
#include <services/window/op.h>
#include <utils/err.h>

namespace eka2l1::epoc {
    anim_executor::anim_executor(canvas_base *canvas)
        : canvas_(canvas) {
        if (canvas_) {
            canvas_->add_canvas_observer(this);
        }
    }

    anim_executor::~anim_executor() {
        if (canvas_) {
            canvas_->remove_canvas_observer(this);
        }
    }

    void anim_executor::on_window_destroyed(canvas_interface *obj) {
        canvas_ = nullptr;
    }

    anim_dll::anim_dll(window_server_client_ptr client, screen *scr, anim_executor_factory *factory,
        const std::int32_t hosted_dll)
        : window_client_obj(client, scr)
        , factory_(factory)
        , hosted_dll_(hosted_dll) {
    }

    anim_dll::~anim_dll() {
        if (hosted_dll_ > 0) {
            if (anim_host_server *host = client->get_ws().anim_host()) {
                epoc::anim_host_request request;
                request.header_.type_ = epoc::anim_host_request_free_dll;
                request.header_.dll_ = hosted_dll_;

                host->submit(std::move(request));
            }
        }
    }

    // The arguments of an animation command follow its fixed part in the command buffer.
    template <typename T>
    static std::vector<std::uint8_t> trailing_arguments(const ws_cmd &cmd) {
        if (cmd.header.cmd_len <= sizeof(T)) {
            return {};
        }

        const std::uint8_t *start = reinterpret_cast<const std::uint8_t *>(cmd.data_ptr) + sizeof(T);
        return std::vector<std::uint8_t>(start, start + (cmd.header.cmd_len - sizeof(T)));
    }

    bool anim_dll::execute_hosted_command(service::ipc_context &ctx, ws_cmd &cmd) {
        window_server &ws = client->get_ws();
        anim_host_server *host = ws.anim_host();
        const ws_anim_dll_opcode op = static_cast<ws_anim_dll_opcode>(cmd.header.op);

        epoc::anim_host_request request;
        request.header_.dll_ = hosted_dll_;

        switch (op) {
        case ws_anim_dll_op_create_instance:
        case ws_anim_dll_op_create_instance_sprite: {
            const anim_create_instance_args *args = reinterpret_cast<const anim_create_instance_args *>(cmd.data_ptr);
            const bool is_sprite = (op == ws_anim_dll_op_create_instance_sprite);

            request.header_.type_ = epoc::anim_host_request_create;
            request.header_.arg0_ = static_cast<std::int32_t>(args->anim_type_);
            request.header_.arg1_ = is_sprite ? epoc::anim_host_create_sprite : 0;
            request.data_ = trailing_arguments<anim_create_instance_args>(cmd);

            if (!is_sprite) {
                // The window handle names a canvas of this client.
                canvas_base *canvas = reinterpret_cast<canvas_base *>(client->get_object(args->win_handle_));
                if (!canvas) {
                    ctx.complete(epoc::error_bad_handle);
                    return false;
                }

                const eka2l1::vec2 size = canvas->size();
                request.header_.window_width_ = size.x;
                request.header_.window_height_ = size.y;
                request.header_.arg1_ |= epoc::anim_host_create_has_focus;
            }

            // The host's answer is the animation's handle, which the client uses from here on.
            request.done_ = ws.defer_reply(ctx);
            host->submit(std::move(request));
            return false;
        }

        case ws_anim_dll_op_command:
        case ws_anim_dll_op_command_reply: {
            const anim_request_info *info = reinterpret_cast<const anim_request_info *>(cmd.data_ptr);

            request.header_.anim_ = static_cast<std::int32_t>(info->handle_);
            request.header_.arg0_ = static_cast<std::int32_t>(info->opcode_);
            request.data_ = trailing_arguments<anim_request_info>(cmd);

            if (op == ws_anim_dll_op_command) {
                // Nothing comes back from a plain command, so the client does not wait for it.
                request.header_.type_ = epoc::anim_host_request_command;
                ctx.complete(epoc::error_none);
            } else {
                request.header_.type_ = epoc::anim_host_request_command_reply;
                request.done_ = ws.defer_reply(ctx);
            }

            host->submit(std::move(request));
            return false;
        }

        case ws_anim_dll_op_destroy_instance:
            request.header_.type_ = epoc::anim_host_request_destroy;
            request.header_.anim_ = *reinterpret_cast<const std::int32_t *>(cmd.data_ptr);

            ctx.complete(epoc::error_none);
            host->submit(std::move(request));
            return false;

        case ws_anim_dll_op_free:
            // The destructor tells the host.
            ctx.complete(epoc::error_none);
            client->delete_object(cmd.obj_handle);
            return true;

        default:
            LOG_ERROR(SERVICE_WINDOW, "Unimplemented AnimDll opcode for a hosted DLL: 0x{:x}", cmd.header.op);
            ctx.complete(epoc::error_none);
            return false;
        }
    }

    bool anim_dll::execute_command(service::ipc_context &ctx, ws_cmd &cmd) {
        if (hosted_dll_ > 0) {
            return execute_hosted_command(ctx, cmd);
        }

        ws_anim_dll_opcode op = static_cast<decltype(op)>(cmd.header.op);
        bool quit = false;

        switch (op) {
        case ws_anim_dll_op_create_instance: {
            if (!factory_) {
                LOG_WARN(SERVICE_WINDOW, "No factory present to create instance of animation!");
                ctx.complete(epoc::error_none);
                break;
            }

            anim_create_instance_args *anim_args = reinterpret_cast<anim_create_instance_args *>(cmd.data_ptr);
            canvas_base *canvas = reinterpret_cast<canvas_base*>(client->get_object(anim_args->win_handle_));

            if (canvas == nullptr) {
                ctx.complete(epoc::error_bad_handle);
                break;
            }

            auto executor = factory_->new_executor(canvas, anim_args->anim_type_);
            if (executor == nullptr) {
                LOG_TRACE(SERVICE_WINDOW, "Can't create animation from animation factory \"{}\"!", factory_->name());
                ctx.complete(epoc::error_general);

                break;
            }

            ctx.complete(static_cast<int>(executors_.add(executor)));
            break;
        }

        case ws_anim_dll_op_command_reply: {
            if (!factory_) {
                ctx.complete(epoc::error_none);
                break;
            }

            anim_request_info *req_info = reinterpret_cast<anim_request_info *>(cmd.data_ptr);
            std::unique_ptr<anim_executor> *executor = executors_.get(req_info->handle_);

            if (!executor) {
                ctx.complete(epoc::error_bad_handle);
                break;
            }

            void *data_ptr = ctx.get_descriptor_argument_ptr(1);
            ctx.complete((*executor)->handle_request(req_info->opcode_, data_ptr));

            break;
        }

        case ws_anim_dll_op_free: {
            ctx.complete(epoc::error_none);
            client->delete_object(cmd.obj_handle);

            quit = true;
            break;
        }

        case ws_anim_dll_op_destroy_instance: {
            if (!factory_) {
                ctx.complete(epoc::error_none);
                break;
            }
            executors_.remove(*reinterpret_cast<std::uint32_t *>(cmd.data_ptr));
            ctx.complete(epoc::error_none);
            break;
        }

        default: {
            LOG_ERROR(SERVICE_WINDOW, "Unimplemented AnimDll opcode: 0x{:x}", cmd.header.op);
            ctx.complete(epoc::error_none);
            break;
        }
        }

        return quit;
    }
}
