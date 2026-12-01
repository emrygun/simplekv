#include "table/format.h"

#include "util/coding.h"

namespace simplekv {

namespace {
constexpr std::uint64_t kTableMagic = 0x6d6b765f73737431ULL;  // "mkv_sst1"
}  // namespace

void BlockHandle::EncodeTo(std::string* dst) const {
    PutVarint64(dst, offset);
    PutVarint64(dst, size);
}

bool BlockHandle::DecodeFrom(std::string_view* input) {
    return GetVarint64(input, &offset) && GetVarint64(input, &size);
}

void Footer::EncodeTo(std::string* dst) const {
    PutFixed64(dst, filter.offset);
    PutFixed64(dst, filter.size);
    PutFixed64(dst, index.offset);
    PutFixed64(dst, index.size);
    PutFixed64(dst, max_seq);
    PutFixed64(dst, kTableMagic);
}

bool Footer::DecodeFrom(std::string_view input) {
    if (input.size() != kEncodedLength) {
        return false;
    }
    const auto field = [&](int i) { return DecodeFixed64(input.data() + 8 * i); };
    if (field(5) != kTableMagic) {
        return false;
    }
    filter = {field(0), field(1)};
    index = {field(2), field(3)};
    max_seq = field(4);
    return true;
}

}  // namespace simplekv
