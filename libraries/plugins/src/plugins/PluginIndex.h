//
//  PluginIndex.h
//  libraries/plugins/src/plugins
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once

#include <cstddef>

// The entry of a plugin list (DisplayPluginList, InputPluginList: a std::vector of shared pointers) at an index a
// caller handed in, or an empty pointer when the index is not in the list. For indexes that come from outside the
// app's own code, a script's number above all: the caller tests the pointer and gives its own empty answer.
template <typename List>
typename List::value_type pluginAtIndex(const List& list, int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= list.size()) {
        return typename List::value_type();
    }
    return list[static_cast<std::size_t>(index)];
}
