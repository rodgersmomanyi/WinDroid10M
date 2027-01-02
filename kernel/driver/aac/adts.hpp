// Pure ISO/IEC 14496-3 / 13818-7 ADTS <-> Raw AAC framing and HEAACWAVEINFO user-data helpers.
// No Windows headers so this logic can be unit-tested standalone outside the guest.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace pntaac {

constexpr uint32_t kSampleRates[13] = {
    96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350,
};

inline uint8_t sample_rate_index(uint32_t rate) {
    for (uint8_t i = 0; i < 13; ++i) {
        if (kSampleRates[i] == rate) return i;
    }
    // Pick nearest standard MPEG-4 rate if non-standard.
    uint8_t best = 3;  // 48000 Hz
    uint32_t best_diff = 0xFFFFFFFFu;
    for (uint8_t i = 0; i < 13; ++i) {
        const uint32_t diff = kSampleRates[i] > rate ? kSampleRates[i] - rate : rate - kSampleRates[i];
        if (diff < best_diff) {
            best_diff = diff;
            best = i;
        }
    }
    return best;
}

inline uint32_t sample_rate_from_index(uint8_t idx) {
    return idx < 13 ? kSampleRates[idx] : 48000u;
}

inline uint8_t channel_config_from_count(uint32_t channels) {
    if (channels >= 1 && channels <= 6) return static_cast<uint8_t>(channels);
    if (channels == 8) return 7;
    return 2;
}

inline uint32_t channel_count_from_config(uint8_t cfg) {
    if (cfg >= 1 && cfg <= 6) return cfg;
    if (cfg == 7) return 8;
    return 2;
}

// Builds a standard 2-byte MPEG-4 AudioSpecificConfig (ISO/IEC 14496-3 1.6.2.1):
//   5 bits: audioObjectType (2 = AAC-LC)
//   4 bits: samplingFrequencyIndex
//   4 bits: channelConfiguration
//   3 bits: GASpecificConfig (frameLengthFlag=0, dependsOnCoreCoder=0, extensionFlag=0)
inline void make_audio_specific_config(uint8_t audio_object_type, uint32_t sample_rate, uint32_t channels, uint8_t out[2]) {
    const uint8_t aot = (audio_object_type >= 1 && audio_object_type <= 31) ? audio_object_type : 2;
    const uint8_t fi = sample_rate_index(sample_rate);
    const uint8_t ch = channel_config_from_count(channels);
    out[0] = static_cast<uint8_t>((aot << 3) | (fi >> 1));
    out[1] = static_cast<uint8_t>(((fi & 1) << 7) | (ch << 3));
}

// Parses a 2-byte AudioSpecificConfig into (audioObjectType, sampleRate, channels).
inline bool parse_audio_specific_config(const uint8_t* asc, size_t len, uint8_t& aot, uint32_t& rate, uint32_t& channels) {
    if (!asc || len < 2) return false;
    const uint8_t o = static_cast<uint8_t>((asc[0] >> 3) & 0x1F);
    const uint8_t fi = static_cast<uint8_t>(((asc[0] & 0x07) << 1) | ((asc[1] >> 7) & 1));
    const uint8_t ch = static_cast<uint8_t>((asc[1] >> 3) & 0x0F);
    if (o == 0 || fi >= 13) return false;
    aot = o;
    rate = sample_rate_from_index(fi);
    channels = channel_count_from_config(ch);
    return true;
}

// Builds MF_MT_USER_DATA for MFAudioFormat_AAC:
//   12-byte HEAACWAVEINFO tail:
//     +0  uint16_t wPayloadType (0 = raw, 1 = ADTS)
//     +2  uint16_t wAudioProfileLevelIndication (e.g., 0x29 = AAC-LC L2, 0xFE = unspecified)
//     +4  uint16_t wStructType (0)
//     +6  uint16_t wReserved1 (0)
//     +8  uint32_t dwReserved2 (0)
//   +12.. AudioSpecificConfig bytes
inline size_t build_heaac_user_data(uint16_t payload_type, uint16_t profile_level, const uint8_t* asc, size_t asc_len,
                                    uint8_t* out, size_t cap) {
    const size_t total = 12 + asc_len;
    if (!out || cap < total) return 0;
    memset(out, 0, total);
    out[0] = static_cast<uint8_t>(payload_type & 0xFF);
    out[1] = static_cast<uint8_t>((payload_type >> 8) & 0xFF);
    out[2] = static_cast<uint8_t>(profile_level & 0xFF);
    out[3] = static_cast<uint8_t>((profile_level >> 8) & 0xFF);
    if (asc && asc_len) memcpy(out + 12, asc, asc_len);
    return total;
}

enum class AdtsStatus {
    Ok,
    NeedMoreData,
    NoSync,
};

struct AdtsFrame {
    size_t offset = 0;         // start of syncword in input buffer
    size_t header_len = 0;     // 7 (no CRC) or 9 (with CRC)
    size_t frame_len = 0;      // full ADTS frame length including header
    size_t payload_len = 0;    // frame_len - header_len
    uint8_t audio_object_type = 2;
    uint8_t freq_index = 3;
    uint8_t chan_cfg = 2;
    uint8_t num_raw_blocks = 1;  // number_of_raw_data_blocks_in_frame + 1
};

// Finds and validates the next complete ADTS frame in [data, data + len).
// If NeedMoreData is returned, out.offset indicates the syncword offset so the caller can discard garbage before it.
inline AdtsStatus parse_adts_frame(const uint8_t* data, size_t len, AdtsFrame& out) {
    out = {};
    if (!data || len == 0) return AdtsStatus::NoSync;
    for (size_t i = 0; i < len; ++i) {
        if (data[i] != 0xFF) continue;
        if (i + 1 >= len) {
            out.offset = i;
            return AdtsStatus::NeedMoreData;
        }
        // Syncword 0xFFF (12 bits) + layer == 00 (bits 2..1 of byte 1).
        if ((data[i + 1] & 0xF6) != 0xF0) continue;
        if (i + 7 > len) {
            out.offset = i;
            return AdtsStatus::NeedMoreData;
        }
        const uint8_t protection_absent = data[i + 1] & 1;
        const size_t header_len = protection_absent ? 7u : 9u;
        const uint8_t profile = static_cast<uint8_t>((data[i + 2] >> 6) & 0x03);
        const uint8_t freq_idx = static_cast<uint8_t>((data[i + 2] >> 2) & 0x0F);
        const uint8_t chan_cfg = static_cast<uint8_t>(((data[i + 2] & 0x01) << 2) | ((data[i + 3] >> 6) & 0x03));
        const size_t frame_len =
            (static_cast<size_t>(data[i + 3] & 0x03) << 11) |
            (static_cast<size_t>(data[i + 4]) << 3) |
            static_cast<size_t>((data[i + 5] >> 5) & 0x07);
        const uint8_t rdb = static_cast<uint8_t>((data[i + 6] & 0x03) + 1);

        if (freq_idx >= 13 || frame_len < header_len || frame_len > 8192) continue;
        if (i + frame_len > len) {
            out.offset = i;
            return AdtsStatus::NeedMoreData;
        }
        // If another frame immediately follows in the buffer, sanity-check its syncword to avoid false syncs.
        if (i + frame_len + 2 <= len) {
            if (data[i + frame_len] != 0xFF || (data[i + frame_len + 1] & 0xF6) != 0xF0) continue;
        }
        out.offset = i;
        out.header_len = header_len;
        out.frame_len = frame_len;
        out.payload_len = frame_len - header_len;
        out.audio_object_type = static_cast<uint8_t>(profile + 1);
        out.freq_index = freq_idx;
        out.chan_cfg = chan_cfg;
        out.num_raw_blocks = rdb;
        return AdtsStatus::Ok;
    }
    return AdtsStatus::NoSync;
}

// Writes a 7-byte MPEG-4 ADTS header (protection_absent = 1, no CRC) for one raw AAC access unit.
inline bool write_adts_header(uint8_t hdr[7], uint8_t audio_object_type, uint8_t freq_index, uint8_t chan_cfg, size_t raw_len) {
    const size_t frame_len = 7 + raw_len;
    // HE-AAC (AOT 5 = SBR, 29 = PS) carries extension data inside the raw payload; ADTS profile signals AAC-LC (AOT 2).
    const uint8_t adts_aot = (audio_object_type == 5 || audio_object_type == 29) ? 2 : audio_object_type;
    if (!hdr || freq_index >= 13 || frame_len > 0x1FFF || adts_aot == 0 || adts_aot > 4) return false;
    const uint8_t profile = static_cast<uint8_t>(adts_aot - 1);
    hdr[0] = 0xFF;
    hdr[1] = 0xF1;  // MPEG-4 (ID=0), layer=00, protection_absent=1
    hdr[2] = static_cast<uint8_t>((profile << 6) | (freq_index << 2) | ((chan_cfg >> 2) & 1));
    hdr[3] = static_cast<uint8_t>(((chan_cfg & 3) << 6) | ((frame_len >> 11) & 3));
    hdr[4] = static_cast<uint8_t>((frame_len >> 3) & 0xFF);
    hdr[5] = static_cast<uint8_t>(((frame_len & 7) << 5) | 0x1F);  // buffer_fullness = 0x7FF (VBR)
    hdr[6] = 0xFC;  // buffer_fullness low 6 bits = 0x3F, num_raw_data_blocks = 0
    return true;
}

}  // namespace pntaac
