#pragma once
// Finds objects that carry the same GUID in several UI files. The game registers
// objects by GUID. A copied file that keeps the GUIDs of its template can make the
// scene loader wait forever, before the title screen and without a log entry.
// Audit: Native/Documentation/reverse-engineering/modloader-ui-files-20261230.md
#include "merge.h"

namespace guids {
using phx::Bytes;
using Files = std::map<std::string, Bytes>;
struct Shared { std::string file, other; size_t count{}; Bytes example; }; // file comes from a mod

inline std::vector<Bytes> of(const Bytes& data) {
    std::vector<Bytes> out;
    const auto file = phx::load(data);
    phx::walk(*file.root, [&](const phx::Node& n) { if (!n.guid.empty()) out.push_back(n.guid); });
    return out;
}
// original: all UI files of the game. mods: what the mods finally put in place.
// Pairs the game itself has are fine, it ships seven of them and starts.
inline std::vector<Shared> find(const Files& original, const Files& mods, std::vector<std::string>& unreadable) {
    std::map<Bytes, std::vector<std::string>> now, before; // a file appears once per object
    for (const auto& [n, data] : mods) try { for (auto& g : of(data)) now[g].push_back(n); } catch (const phx::Error&) { unreadable.push_back(n); }
    for (const auto& [n, data] : original) {
        std::vector<Bytes> list;
        try { list = of(data); } catch (const phx::Error&) { continue; }
        for (const auto& g : list) {
            const auto it = now.find(g);
            if (it == now.end()) continue;
            before[g].push_back(n);
            if (!mods.contains(n)) it->second.push_back(n);
        }
    }
    std::map<std::pair<std::string, std::string>, Shared> pairs;
    for (const auto& [g, files] : now) {
        const auto& old = before[g];
        std::set<std::pair<std::string, std::string>> counted;
        for (size_t i = 0; i < files.size(); ++i) for (size_t k = i + 1; k < files.size(); ++k) {
            auto a = files[i], b = files[k];
            if (std::ranges::count(old, a) > (a == b ? 1 : 0) && std::ranges::count(old, b)) continue;
            // Name the added file first, it is the likely copy.
            if (!mods.contains(a) || (mods.contains(b) && original.contains(a) && !original.contains(b))) std::swap(a, b);
            if (!mods.contains(a) || !counted.emplace(a, b).second) continue;
            auto& s = pairs[{a, b}];
            if (!s.count++) s = {a, b, 1, g};
        }
    }
    std::vector<Shared> out;
    for (auto& p : pairs) out.push_back(std::move(p.second));
    return out;
}
} // namespace guids
