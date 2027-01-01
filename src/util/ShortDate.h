#pragma once

#include <cstdint>
#include <string>

// Dates as the lists of mails, texts and sites show them.
namespace shortdate {

// "10:02" today, "Yesterday", "27 Dec", "27 Dec 2024". Empty for 0.
std::string of(int64_t utc);
// "27 Dec", "27 Dec 2024".
std::string day(int64_t utc);
// "Today, 10:02", "Yesterday, 10:02", "27 Dec, 10:02".
std::string withTime(int64_t utc);
// "Today", "Yesterday", "27 Dec".
std::string heading(int64_t utc);

}  // namespace shortdate
