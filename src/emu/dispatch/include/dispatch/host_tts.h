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

#include <common/buffer.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace eka2l1::dispatch {
    /**
     * \brief Recognise a request for the phone's built-in speech synthesiser.
     *
     * S60 programs speak through the audio player: they "play" a descriptor that
     * starts with "(tts)" and carries the text, and a controller in the phone's
     * firmware turns it into sound. That controller is not emulated.
     *
     * \returns The text to speak, or nothing when the data is ordinary audio.
     */
    std::optional<std::u16string> extract_tts_request(const std::uint8_t *data, const std::size_t size);

    /**
     * \brief Speak text with the host's synthesiser, into a complete WAV file image.
     * \returns False when the host has no synthesiser to offer.
     */
    bool synthesize_speech_wave(const std::u16string &text, std::vector<std::uint8_t> &wave);

    /// A seekable stream over bytes it owns, for handing generated audio to a player.
    class memory_rw_stream : public common::rw_stream {
        std::vector<std::uint8_t> data_;
        std::uint64_t pos_ = 0;

    public:
        explicit memory_rw_stream(std::vector<std::uint8_t> data)
            : data_(std::move(data)) {
        }

        void seek(const std::int64_t amount, common::seek_where wh) override;
        bool valid() override { return pos_ <= data_.size(); }
        std::uint64_t left() override { return (pos_ < data_.size()) ? (data_.size() - pos_) : 0; }
        std::uint64_t tell() override { return pos_; }
        std::uint64_t size() override { return data_.size(); }
        std::uint64_t read(void *buf, const std::uint64_t read_size) override;
        std::uint64_t write(const void *buf, const std::uint64_t write_size) override;
    };
}
