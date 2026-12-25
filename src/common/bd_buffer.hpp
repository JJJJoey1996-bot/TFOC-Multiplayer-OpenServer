#pragma once
// BitDemon BdReader / BdWriter matching TFOC.exe (2012 Demonware):
// - ByteMode: unaligned raw bytes, optional 8-bit tag when type_checked=true
// - BitMode: LSB-first bit cursor matching 0x00F1DED0 / 0x00F1E370
// - Type tags in BitMode: 5-bit ranged uint [0..31] matching 0x00F1DFC0 / 0x00F1E6C0
//   (NO extra 1-bit header per tag; only ONE 1-bit m_typeChecked flag after opcode/msgType)
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

namespace tfoc::bd {

enum class StreamMode { ByteMode, BitMode };

enum class DataType : uint8_t {
    NoType = 0x0,
    BoolType = 0x1,
    SignedChar8 = 0x2,
    UnsignedChar8 = 0x3,
    WChar16 = 0x4,
    Int16 = 0x5,
    UInt16 = 0x6,
    Int32 = 0x7,
    UInt32 = 0x8,
    Int64 = 0x9,
    UInt64 = 0xA,
    RangedInt32 = 0xB,
    RangedUInt32 = 0xC,
    Float32 = 0xD,
    Float64 = 0xE,
    RangedFloat32 = 0xF,
    String = 0x10,
    UString = 0x11,
    MbString = 0x12,
    Blob = 0x13,
    Nan = 0x14,
    Full = 0x15,
};

inline uint32_t bit_width_for_range(uint32_t range) {
    if (range == 0) return 0;
    uint32_t bits = 0;
    uint32_t v = range;
    while (v > 0) {
        ++bits;
        v >>= 1;
    }
    return bits;
}

class BdWriter {
public:
    explicit BdWriter(std::vector<uint8_t>& out) : out_(out) {}

    void set_mode(StreamMode m) { mode_ = m; }
    StreamMode mode() const { return mode_; }
    void set_type_checked(bool tc) { type_checked_ = tc; }
    bool type_checked() const { return type_checked_; }
    size_t bit_position() const { return bit_pos_; }

    void flush() {
        // Data is written directly into out_ bit-by-bit; trailing bits in last byte stay 0.
        if (mode_ == StreamMode::ByteMode) {
            bit_pos_ = out_.size() * 8;
        } else {
            size_t rem = bit_pos_ & 7;
            if (rem != 0) bit_pos_ += (8 - rem);
        }
    }

    // LSB-first bit writer matching TFOC.exe 0x00F1E370
    void write_bits(const uint8_t* buf, size_t count) {
        for (size_t i = 0; i < count; ++i) {
            uint8_t bit = (buf[i >> 3] >> (i & 7)) & 1u;
            size_t byte_idx = bit_pos_ >> 3;
            size_t bit_idx = bit_pos_ & 7;
            if (byte_idx >= out_.size()) out_.push_back(0);
            if (bit) out_[byte_idx] |= static_cast<uint8_t>(1u << bit_idx);
            else out_[byte_idx] &= static_cast<uint8_t>(~(1u << bit_idx));
            ++bit_pos_;
        }
    }

    void write_raw(const uint8_t* buf, size_t len) {
        if (mode_ == StreamMode::BitMode) {
            write_bits(buf, len * 8);
        } else {
            out_.insert(out_.end(), buf, buf + len);
            bit_pos_ = out_.size() * 8;
        }
    }

    void write_fixed_bytes_raw(const uint8_t* buf, size_t len) {
        write_raw(buf, len);
    }

    void write_type_checked_bit(bool value) {
        type_checked_ = value;
        uint8_t b = value ? 1u : 0u;
        write_bits(&b, 1);
    }

    void write_type_checked_bit() {
        write_type_checked_bit(type_checked_);
    }

    void write_ranged_u32(uint32_t value, uint32_t min_v, uint32_t max_v) {
        if (value < min_v) value = min_v;
        if (value > max_v) value = max_v;
        uint32_t delta = value - min_v;
        uint32_t bits = bit_width_for_range(max_v - min_v);
        uint8_t b[4];
        std::memcpy(b, &delta, 4);
        if (bits > 0) write_bits(b, bits);
    }

    // TFOC.exe 0x00F1E6C0: in BitMode, tag is a 5-bit ranged uint [0..31]
    void write_tag(DataType dt) {
        if (!type_checked_) return;
        if (mode_ == StreamMode::ByteMode) {
            out_.push_back(static_cast<uint8_t>(dt));
            bit_pos_ = out_.size() * 8;
        } else {
            write_ranged_u32(static_cast<uint32_t>(dt), 0, 31);
        }
    }

    void write_bool(bool v) {
        write_tag(DataType::BoolType);
        uint8_t b = v ? 1u : 0u;
        if (mode_ == StreamMode::BitMode) write_bits(&b, 1);
        else { out_.push_back(b); bit_pos_ = out_.size() * 8; }
    }

    void write_u8(uint8_t v) {
        write_tag(DataType::UnsignedChar8);
        write_raw(&v, 1);
    }

    void write_u16(uint16_t v) {
        write_tag(DataType::UInt16);
        uint8_t b[2]; std::memcpy(b, &v, 2);
        write_raw(b, 2);
    }

    void write_u32(uint32_t v) {
        write_tag(DataType::UInt32);
        uint8_t b[4]; std::memcpy(b, &v, 4);
        write_raw(b, 4);
    }

    void write_i32(int32_t v) {
        write_tag(DataType::Int32);
        uint8_t b[4]; std::memcpy(b, &v, 4);
        write_raw(b, 4);
    }

    void write_i64(int64_t v) {
        write_tag(DataType::Int64);
        uint8_t b[8]; std::memcpy(b, &v, 8);
        write_raw(b, 8);
    }

    void write_u64(uint64_t v) {
        write_tag(DataType::UInt64);
        uint8_t b[8]; std::memcpy(b, &v, 8);
        write_raw(b, 8);
    }

    void write_float(float v) {
        write_tag(DataType::Float32);
        uint8_t b[4]; std::memcpy(b, &v, 4);
        write_raw(b, 4);
    }

    void write_string(const std::string& s) {
        write_tag(DataType::String);
        write_raw(reinterpret_cast<const uint8_t*>(s.data()), s.size());
        uint8_t nul = 0;
        write_raw(&nul, 1);
    }

    void write_blob(const uint8_t* data, size_t len) {
        write_tag(DataType::Blob);
        uint32_t l = static_cast<uint32_t>(len);
        uint8_t lb[4]; std::memcpy(lb, &l, 4);
        write_raw(lb, 4);
        if (len > 0) write_raw(data, len);
    }

    void write_blob(const std::vector<uint8_t>& v) {
        write_blob(v.data(), v.size());
    }

    // Demonware TFOC.exe blob format verified at 0x00F1BFB0 / 0x00F1BCD0:
    //   [tag 0x13] [write_u32(len) WITH tag 0x08] [raw bytes]
    void write_dw_blob(const uint8_t* data, size_t len) {
        write_tag(DataType::Blob);
        write_u32(static_cast<uint32_t>(len));
        if (len > 0) write_raw(data, len);
    }

    void write_dw_blob(const std::vector<uint8_t>& v) {
        write_dw_blob(v.data(), v.size());
    }

private:
    std::vector<uint8_t>& out_;
    size_t bit_pos_ = 0;
    StreamMode mode_ = StreamMode::ByteMode;
    bool type_checked_ = false;
};

class BdReader {
public:
    BdReader(const uint8_t* data, size_t len) : data_(data), len_(len), total_bits_(len * 8) {}
    explicit BdReader(const std::vector<uint8_t>& v) : data_(v.data()), len_(v.size()), total_bits_(v.size() * 8) {}

    void set_mode(StreamMode m) { mode_ = m; }
    StreamMode mode() const { return mode_; }
    void set_type_checked(bool tc) { type_checked_ = tc; }
    bool type_checked() const { return type_checked_; }
    size_t bit_position() const { return bit_pos_; }
    size_t position() const { return (bit_pos_ + 7) >> 3; }
    size_t remaining_bytes() const { size_t p = position(); return p < len_ ? len_ - p : 0; }
    size_t remaining_bits() const { return bit_pos_ < total_bits_ ? total_bits_ - bit_pos_ : 0; }

    // LSB-first bit reader matching TFOC.exe 0x00F1DED0
    bool read_bits(uint8_t* out, size_t count) {
        if (bit_pos_ + count > total_bits_) return false;
        size_t out_bytes = (count + 7) >> 3;
        std::memset(out, 0, out_bytes);
        for (size_t i = 0; i < count; ++i) {
            uint8_t bit = (data_[bit_pos_ >> 3] >> (bit_pos_ & 7)) & 1u;
            if (bit) out[i >> 3] |= static_cast<uint8_t>(1u << (i & 7));
            ++bit_pos_;
        }
        return true;
    }

    bool read_raw(uint8_t* out, size_t len) {
        if (mode_ == StreamMode::BitMode) return read_bits(out, len * 8);
        size_t p = bit_pos_ >> 3;
        if (p + len > len_) return false;
        std::memcpy(out, data_ + p, len);
        bit_pos_ = (p + len) * 8;
        return true;
    }

    bool read_type_checked_bit() {
        uint8_t b = 0;
        if (!read_bits(&b, 1)) return false;
        type_checked_ = (b != 0);
        return true;
    }

    bool read_ranged_u32(uint32_t& out_v, uint32_t min_v, uint32_t max_v) {
        uint32_t bits = bit_width_for_range(max_v - min_v);
        uint32_t delta = 0;
        if (bits > 0) {
            uint8_t b[4]{};
            if (!read_bits(b, bits)) return false;
            std::memcpy(&delta, b, 4);
        }
        uint32_t val = delta + min_v;
        if (val > max_v) val = max_v;
        out_v = val;
        return true;
    }

    // TFOC.exe 0x00F1DFC0: in BitMode, tag is a 5-bit ranged uint [0..31]
    bool read_tag(uint8_t& out_tag) {
        if (!type_checked_) { out_tag = 0; return true; }
        if (mode_ == StreamMode::ByteMode) {
            return read_raw(&out_tag, 1);
        }
        uint32_t t = 0;
        if (!read_ranged_u32(t, 0, 31)) return false;
        out_tag = static_cast<uint8_t>(t);
        return true;
    }

    bool read_bool(bool& v) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        uint8_t b = 0;
        if (mode_ == StreamMode::BitMode) {
            if (!read_bits(&b, 1)) return false;
        } else {
            if (!read_raw(&b, 1)) return false;
        }
        v = (b != 0);
        return true;
    }

    bool read_u8(uint8_t& v) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        return read_raw(&v, 1);
    }

    bool read_u16(uint16_t& v) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        uint8_t b[2];
        if (!read_raw(b, 2)) return false;
        std::memcpy(&v, b, 2);
        return true;
    }

    bool read_u32(uint32_t& v) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        uint8_t b[4];
        if (!read_raw(b, 4)) return false;
        std::memcpy(&v, b, 4);
        return true;
    }

    bool read_i32(int32_t& v) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        uint8_t b[4];
        if (!read_raw(b, 4)) return false;
        std::memcpy(&v, b, 4);
        return true;
    }

    bool peek_tag(uint8_t& out_tag) const {
        if (!type_checked_) { out_tag = 0; return true; }
        if (mode_ == StreamMode::ByteMode) {
            size_t p = bit_pos_ >> 3;
            if (p >= len_) return false;
            out_tag = data_[p];
            return true;
        }
        return false;
    }

    bool read_i64(int64_t& v) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        uint8_t b[8];
        if (!read_raw(b, 8)) return false;
        std::memcpy(&v, b, 8);
        return true;
    }

    bool read_u64(uint64_t& v) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        uint8_t b[8];
        if (!read_raw(b, 8)) return false;
        std::memcpy(&v, b, 8);
        return true;
    }

    bool read_float(float& v) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        uint8_t b[4];
        if (!read_raw(b, 4)) return false;
        std::memcpy(&v, b, 4);
        return true;
    }

    bool read_string(std::string& s) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        s.clear();
        for (size_t i = 0; i < 4096; ++i) {
            uint8_t c = 0;
            if (!read_raw(&c, 1)) return false;
            if (c == 0) return true;
            s.push_back(static_cast<char>(c));
        }
        return false;
    }

    bool read_blob(std::vector<uint8_t>& v, size_t max_len = 65536) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        uint8_t lb[4];
        if (!read_raw(lb, 4)) return false;
        uint32_t n = 0;
        std::memcpy(&n, lb, 4);
        if (n > max_len) return false;
        v.resize(n);
        if (n == 0) return true;
        return read_raw(v.data(), n);
    }

    // Demonware TFOC.exe blob format verified at 0x00F1BFB0 / 0x00F1BCD0:
    //   [tag 0x13] [read_u32(len) WITH tag 0x08] [raw bytes]
    bool read_dw_blob(std::vector<uint8_t>& v, size_t max_len = 4 * 1024 * 1024) {
        uint8_t t = 0;
        if (!read_tag(t)) return false;
        uint32_t n = 0;
        if (!read_u32(n)) return false;
        if (n > max_len) return false;
        v.resize(n);
        if (n == 0) return true;
        return read_raw(v.data(), n);
    }

    bool read_fixed_bytes_raw(uint8_t* out, size_t n) {
        return read_raw(out, n);
    }

private:
    const uint8_t* data_;
    size_t len_;
    size_t total_bits_;
    size_t bit_pos_ = 0;
    StreamMode mode_ = StreamMode::ByteMode;
    bool type_checked_ = false;
};

} // namespace tfoc::bd
