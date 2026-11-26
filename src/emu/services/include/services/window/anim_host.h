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

#pragma once

#include <kernel/ipc.h>
#include <services/framework.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace eka2l1 {
    class window_server;

    namespace epoc {
        // The wire protocol below mirrors src/guest/animhost/inc/animhostproto.h.
        // Change both together.

        enum anim_host_function {
            anim_host_next = 0,
            anim_host_reply = 1,
            anim_host_raw_event_interest = 2,
            anim_host_post_raw_event = 3,
            anim_host_post_key_event = 4,
            anim_host_log = 5
        };

        enum anim_host_request_type {
            anim_host_request_load_dll = 1,
            anim_host_request_free_dll = 2,
            anim_host_request_create = 3,
            anim_host_request_destroy = 4,
            anim_host_request_command = 5,
            anim_host_request_command_reply = 6,
            anim_host_request_raw_event = 7,
            anim_host_request_focus_changed = 8
        };

        enum anim_host_create_flags {
            anim_host_create_sprite = 1,
            anim_host_create_has_focus = 2
        };

        struct anim_host_request_header {
            std::int32_t serial_ = 0;
            std::int32_t type_ = 0;
            std::int32_t dll_ = 0;
            std::int32_t anim_ = 0;
            std::int32_t arg0_ = 0;
            std::int32_t arg1_ = 0;
            std::int32_t data_length_ = 0;
            std::int32_t window_width_ = 0;
            std::int32_t window_height_ = 0;
        };

        static constexpr std::size_t ANIM_HOST_MAX_DATA = 0x4000;

        /// Called with the host's answer, or with an error code when the host is gone.
        using anim_host_reply_func = std::function<void(const std::int32_t result, const std::vector<std::uint8_t> &reply)>;

        struct anim_host_request {
            anim_host_request_header header_;
            std::vector<std::uint8_t> data_;
            anim_host_reply_func done_;
        };
    }

    std::string get_anim_host_server_name();

    /**
     * \brief Start one of the guest programs the emulator ships with.
     *
     * These are ordinary guest executables kept beside the patch DLLs. The program is
     * copied onto the guest's system drive, where the guest loader can find it, and run.
     *
     * \param name       File name of the program, for example ekaanimhost.exe.
     * \param arguments  The program's command line. Most of them take none.
     * \returns The running process, or null when the program is missing or the guest cannot run it.
     */
    kernel::process *start_bundled_guest_program(system *sys, const std::string &name, const std::u16string &arguments = u"");

    class anim_host_session : public service::typical_session {
    public:
        explicit anim_host_session(service::typical_server *svr, kernel::uid client_ss_uid, epoc::version client_ver);
        ~anim_host_session() override;

        void fetch(service::ipc_context *ctx) override;
    };

    /**
     * \brief The emulator end of the guest process that runs window server ANIM DLLs.
     *
     * A phone loads an ANIM DLL into its window server process. Here the window
     * server is part of the emulator, so the DLL runs in a small guest process
     * (ekaanimhost.exe) instead. That process connects to this server and asks for
     * work; the window server queues requests for it and gets the answers back
     * through a callback.
     *
     * Requests are handed out one at a time, in the order they were submitted.
     */
    class anim_host_server : public service::typical_server {
        friend class anim_host_session;

        std::deque<epoc::anim_host_request> queue_;
        std::optional<epoc::anim_host_request> in_flight_;

        ipc_msg_ptr waiting_ = nullptr; ///< The host's outstanding "next request" message.
        std::int32_t serial_ = 0;
        std::int32_t raw_event_interest_ = 0;

        bool started_ = false;
        bool unavailable_ = false;

        window_server *winserv();
        void pump();
        void fail_all(const std::int32_t reason);

        void next(service::ipc_context *ctx);
        void reply(service::ipc_context *ctx);
        void raw_event_interest(service::ipc_context *ctx);
        void post_raw_event(service::ipc_context *ctx);
        void post_key_event(service::ipc_context *ctx);
        void log(service::ipc_context *ctx);
        void host_disconnected();

    public:
        explicit anim_host_server(system *sys);

        void connect(service::ipc_context &ctx) override;

        /**
         * \brief Make sure the guest host process is running.
         * \returns False when it could not be started; nothing can be submitted then.
         */
        bool start();

        /**
         * \brief Queue a request for the host. The caller must hold the kernel lock.
         *
         * done_ is always called exactly once, possibly before this returns when the
         * host is not available.
         */
        void submit(epoc::anim_host_request request);

        /// True when a hosted animation asked to see raw input before it is delivered.
        bool wants_raw_events() const {
            return started_ && !unavailable_ && (raw_event_interest_ > 0);
        }
    };
}
