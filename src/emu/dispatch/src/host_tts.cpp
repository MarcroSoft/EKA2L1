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

#include <dispatch/host_tts.h>

#include <common/cvt.h>
#include <common/log.h>
#include <common/platform.h>

#include <algorithm>
#include <cstring>

#if EKA2L1_PLATFORM(WIN32)
#include <windows.h>

#include <objbase.h>
#include <sapi.h>
#endif

namespace eka2l1::dispatch {
    static constexpr char TTS_PREFIX[] = "(tts)";
    static constexpr std::size_t TTS_PREFIX_LENGTH = sizeof(TTS_PREFIX) - 1;

    static constexpr std::uint32_t TTS_SAMPLE_RATE = 22050;

    std::optional<std::u16string> extract_tts_request(const std::uint8_t *data, const std::size_t size) {
        if (!data || (size < TTS_PREFIX_LENGTH) || (std::memcmp(data, TTS_PREFIX, TTS_PREFIX_LENGTH) != 0)) {
            return std::nullopt;
        }

        // The text after the marker is UTF-8.
        const std::string text(reinterpret_cast<const char *>(data) + TTS_PREFIX_LENGTH, size - TTS_PREFIX_LENGTH);
        return common::utf8_to_ucs2(text);
    }

    void memory_rw_stream::seek(const std::int64_t amount, common::seek_where wh) {
        std::int64_t base = 0;

        switch (wh) {
        case common::seek_where::cur:
            base = static_cast<std::int64_t>(pos_);
            break;

        case common::seek_where::end:
            base = static_cast<std::int64_t>(data_.size());
            break;

        default:
            break;
        }

        pos_ = static_cast<std::uint64_t>(std::clamp<std::int64_t>(base + amount, 0, static_cast<std::int64_t>(data_.size())));
    }

    std::uint64_t memory_rw_stream::read(void *buf, const std::uint64_t read_size) {
        const std::uint64_t taken = std::min<std::uint64_t>(read_size, left());
        std::memcpy(buf, data_.data() + pos_, taken);
        pos_ += taken;

        return taken;
    }

    std::uint64_t memory_rw_stream::write(const void *buf, const std::uint64_t write_size) {
        // Generated audio is read, never written back.
        return 0;
    }

    static void append_bytes(std::vector<std::uint8_t> &out, const void *data, const std::size_t size) {
        const std::uint8_t *bytes = reinterpret_cast<const std::uint8_t *>(data);
        out.insert(out.end(), bytes, bytes + size);
    }

    template <typename T>
    static void append_value(std::vector<std::uint8_t> &out, const T value) {
        append_bytes(out, &value, sizeof(T));
    }

    // 16-bit mono PCM, wrapped so that any audio player can open it.
    static void build_wave(const std::vector<std::uint8_t> &pcm, std::vector<std::uint8_t> &wave) {
        static constexpr std::uint16_t CHANNELS = 1;
        static constexpr std::uint16_t BITS_PER_SAMPLE = 16;
        static constexpr std::uint16_t BLOCK_ALIGN = CHANNELS * BITS_PER_SAMPLE / 8;

        wave.clear();
        wave.reserve(pcm.size() + 44);

        append_bytes(wave, "RIFF", 4);
        append_value<std::uint32_t>(wave, static_cast<std::uint32_t>(36 + pcm.size()));
        append_bytes(wave, "WAVEfmt ", 8);
        append_value<std::uint32_t>(wave, 16);
        append_value<std::uint16_t>(wave, 1); // PCM
        append_value<std::uint16_t>(wave, CHANNELS);
        append_value<std::uint32_t>(wave, TTS_SAMPLE_RATE);
        append_value<std::uint32_t>(wave, TTS_SAMPLE_RATE * BLOCK_ALIGN);
        append_value<std::uint16_t>(wave, BLOCK_ALIGN);
        append_value<std::uint16_t>(wave, BITS_PER_SAMPLE);
        append_bytes(wave, "data", 4);
        append_value<std::uint32_t>(wave, static_cast<std::uint32_t>(pcm.size()));
        append_bytes(wave, pcm.data(), pcm.size());
    }

#if EKA2L1_PLATFORM(WIN32)
    template <typename T>
    static void release(T *&object) {
        if (object) {
            object->Release();
            object = nullptr;
        }
    }

    static bool speak_to_pcm(const std::u16string &text, std::vector<std::uint8_t> &pcm) {
        // Either result leaves COM usable on this thread: it was just initialised, or already was.
        const HRESULT com_state = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(com_state) && (com_state != RPC_E_CHANGED_MODE)) {
            return false;
        }

        // One voice serves every request; creating it is the slow part.
        static ISpVoice *voice = nullptr;
        if (!voice && FAILED(CoCreateInstance(__uuidof(SpVoice), nullptr, CLSCTX_ALL, __uuidof(ISpVoice),
                reinterpret_cast<void **>(&voice)))) {
            LOG_ERROR(HLE_DISPATCHER, "The host has no speech synthesiser, built-in speech stays silent");
            voice = nullptr;
            return false;
        }

        IStream *memory = nullptr;
        ISpStream *target = nullptr;
        bool spoken = false;

        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = 1;
        format.nSamplesPerSec = TTS_SAMPLE_RATE;
        format.wBitsPerSample = 16;
        format.nBlockAlign = 2;
        format.nAvgBytesPerSec = TTS_SAMPLE_RATE * 2;

        if (SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &memory))
            && SUCCEEDED(CoCreateInstance(__uuidof(SpStream), nullptr, CLSCTX_ALL, __uuidof(ISpStream),
                reinterpret_cast<void **>(&target)))
            && SUCCEEDED(target->SetBaseStream(memory, SPDFID_WaveFormatEx, &format))
            && SUCCEEDED(voice->SetOutput(target, TRUE))) {
            const std::wstring wide(text.begin(), text.end());

            if (SUCCEEDED(voice->Speak(wide.c_str(), SPF_IS_NOT_XML, nullptr))) {
                STATSTG stat{};
                LARGE_INTEGER start{};

                if (SUCCEEDED(memory->Stat(&stat, STATFLAG_NONAME)) && SUCCEEDED(memory->Seek(start, STREAM_SEEK_SET, nullptr))) {
                    pcm.resize(static_cast<std::size_t>(stat.cbSize.QuadPart));

                    ULONG read = 0;
                    spoken = pcm.empty() || SUCCEEDED(memory->Read(pcm.data(), static_cast<ULONG>(pcm.size()), &read));
                    pcm.resize(read);
                }
            }

            // The voice must not keep writing into a stream that is about to go away.
            voice->SetOutput(nullptr, TRUE);
        }

        release(target);
        release(memory);

        return spoken;
    }
#else
    static bool speak_to_pcm(const std::u16string &text, std::vector<std::uint8_t> &pcm) {
        return false;
    }
#endif

    bool synthesize_speech_wave(const std::u16string &text, std::vector<std::uint8_t> &wave) {
        std::vector<std::uint8_t> pcm;

        if (!speak_to_pcm(text, pcm)) {
            return false;
        }

        if (pcm.empty()) {
            // Nothing pronounceable. A player cannot open an empty clip, and the program
            // still waits to be told the utterance finished, so give it a moment of silence.
            pcm.assign(TTS_SAMPLE_RATE / 50 * 2, 0);
        }

        build_wave(pcm, wave);
        return true;
    }
}
