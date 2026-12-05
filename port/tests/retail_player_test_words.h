#pragma once

// OG-255: the object words of the test hosts (retail_player_object_word.h). A test host's objects are
// named fixtures ("car", "driver", ...), so each name is interned once per process (word i + 1 is the
// i-th name) and the recorded traces keep printing the names the original traces print.

#include "retail_player_object_word.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace retail_player_test_words {
inline std::vector<std::string> &names() {
    static std::vector<std::string> table;
    return table;
}
} // namespace retail_player_test_words

// The word of a fixture name (the same word for the same name; never the empty word).
inline RetailPlayerObjectWord testWord(const std::string &name) {
    auto &table = retail_player_test_words::names();
    for (std::size_t i = 0; i < table.size(); ++i)
        if (table[i] == name)
            return RetailPlayerObjectWord(i + 1);
    table.push_back(name);
    return RetailPlayerObjectWord(table.size());
}

// The fixture name of a word; the empty word or a word no fixture name was interned for throws.
inline const std::string &testName(RetailPlayerObjectWord word) {
    const auto &table = retail_player_test_words::names();
    if (!word || word.id() > table.size())
        throw std::logic_error("test object word " + std::to_string(word.id()) + " names no fixture object");
    return table[static_cast<std::size_t>(word.id() - 1)];
}

// "null" for the empty word (the traces' NULL), else the fixture name.
inline std::string testLabel(RetailPlayerObjectWord word) { return word ? testName(word) : std::string("null"); }
