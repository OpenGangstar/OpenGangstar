#include "bres_reader.h"
#include <cstring>

std::string readFragment(const BresReader& bres, uint32_t offset)
{
    auto url = bres.string(offset);
    if (url.size() < 2 || url.front() != '#') bres.fail();
    return url.substr(1);
}

int32_t signedBresWord(const BresReader& bres, uint32_t offset)
{
    const auto bits = bres.word(offset);
    int32_t value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}
