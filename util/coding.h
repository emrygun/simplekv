#ifndef SIMPLEKV_UTIL_CODING_H
#define SIMPLEKV_UTIL_CODING_H

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace simplekv {

// Byte-level encoding helpers (RocksDB: util/coding.h).
//
// Fixed-width integers are stored in the host's native byte order: no
// endianness conversion is done, so encoded files are not portable to a host
// with a different byte order. memcpy is the UB-free way to read an integer at
// an arbitrary offset; it compiles to a single load (no copy), same as a
// reinterpret_cast would.
//
// TODO(stream-vbyte): switch integer encoding (seq footer, lengths) to Stream
// VByte once blocks/SSTs exist; that will also fix the on-disk byte order.

inline void EncodeFixed32(char* dst, std::uint32_t value) {
    std::memcpy(dst, &value, sizeof(value));
}

inline std::uint32_t DecodeFixed32(const char* src) {
    std::uint32_t value;
    std::memcpy(&value, src, sizeof(value));
    return value;
}

inline void PutFixed32(std::string* dst, std::uint32_t value) {
    char buf[sizeof(value)];
    EncodeFixed32(buf, value);
    dst->append(buf, sizeof(buf));
}

inline void EncodeFixed64(char* dst, std::uint64_t value) {
    std::memcpy(dst, &value, sizeof(value));
}

inline std::uint64_t DecodeFixed64(const char* src) {
    std::uint64_t value;
    std::memcpy(&value, src, sizeof(value));
    return value;
}

inline void PutFixed64(std::string* dst, std::uint64_t value) {
    char buf[sizeof(value)];
    EncodeFixed64(buf, value);
    dst->append(buf, sizeof(buf));
}

// Varint32: 7 payload bits per byte, high bit set means "more bytes follow".
// Small lengths (< 128) cost a single byte.
inline void PutVarint32(std::string* dst, std::uint32_t value) {
    while (value >= 0x80) {
        dst->push_back(static_cast<char>(value | 0x80));
        value >>= 7;
    }
    dst->push_back(static_cast<char>(value));
}

// Decodes a varint32 from the front of *input and advances past it.
// Returns false if the input is truncated or longer than 5 bytes.
inline bool GetVarint32(std::string_view* input, std::uint32_t* value) {
    std::uint32_t result = 0;
    for (int shift = 0; shift <= 28 && !input->empty(); shift += 7) {
        const auto byte = static_cast<std::uint8_t>(input->front());
        input->remove_prefix(1);
        result |= static_cast<std::uint32_t>(byte & 0x7f) << shift;
        if ((byte & 0x80) == 0) {
            *value = result;
            return true;
        }
    }
    return false;
}

inline void PutVarint64(std::string* dst, std::uint64_t value) {
    while (value >= 0x80) {
        dst->push_back(static_cast<char>(value | 0x80));
        value >>= 7;
    }
    dst->push_back(static_cast<char>(value));
}

inline bool GetVarint64(std::string_view* input, std::uint64_t* value) {
    std::uint64_t result = 0;
    for (int shift = 0; shift <= 63 && !input->empty(); shift += 7) {
        const auto byte = static_cast<std::uint8_t>(input->front());
        input->remove_prefix(1);
        result |= static_cast<std::uint64_t>(byte & 0x7f) << shift;
        if ((byte & 0x80) == 0) {
            *value = result;
            return true;
        }
    }
    return false;
}

// Length-prefixed slice: varint32(size) | bytes.
inline void PutLengthPrefixed(std::string* dst, std::string_view s) {
    PutVarint32(dst, static_cast<std::uint32_t>(s.size()));
    dst->append(s);
}

// Reads a length-prefixed slice from the front of *input (a view into it, no
// copy) and advances past it.
inline bool GetLengthPrefixed(std::string_view* input, std::string_view* result) {
    std::uint32_t len = 0;
    if (!GetVarint32(input, &len) || input->size() < len) {
        return false;
    }
    *result = input->substr(0, len);
    input->remove_prefix(len);
    return true;
}

}  // namespace simplekv

#endif  // SIMPLEKV_UTIL_CODING_H
