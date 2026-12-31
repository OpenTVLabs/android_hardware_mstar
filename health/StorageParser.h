#pragma once

#include <charconv>
#include <initializer_list>
#include <string_view>

namespace android::hardware::health::V2_1::implementation {

template <typename T>
bool parseNumbers(std::string_view input, int base, std::initializer_list<T*> fields) {
    constexpr auto whitespace = " \t\r\n";
    auto field = fields.begin();
    while (true) {
        auto start = input.find_first_not_of(whitespace);
        if (start == input.npos) return field == fields.end();
        input.remove_prefix(start);
        auto token = input.substr(0, input.find_first_of(whitespace));
        input.remove_prefix(token.size());
        if (base == 16) {
            if (field == fields.end() || token.substr(0, 2) != "0x") return false;
            token.remove_prefix(2);
        }

        T value;
        auto end = token.data() + token.size();
        auto result = std::from_chars(token.data(), end, value, base);
        if (result.ec != std::errc{} || result.ptr != end) return false;
        // Block stats can include discard and flush counters after the HIDL fields.
        if (field != fields.end()) **field++ = value;
    }
}

}  // namespace android::hardware::health::V2_1::implementation
