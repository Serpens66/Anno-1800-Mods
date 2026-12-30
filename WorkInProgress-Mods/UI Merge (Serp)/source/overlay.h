#pragma once
// Finds UI files that several active mods replace, merges them and puts the
// result into the folder of this mod. The mod loader lists that folder
// afterwards, so the merged files are ordinary files of the mod loaded last.
#include "guids.h"
#include "rda.h"
#include <windows.h>
#include <bcrypt.h>
#include <functional>

namespace overlay {
namespace fs = std::filesystem;
using phx::Bytes;
inline constexpr const wchar_t* Folder = L"data\\ui\\studio\\generated";
inline constexpr const char* Prefix = "data/ui/studio/generated/";

inline std::string utf8(std::wstring_view t) {
    std::string out(size_t(WideCharToMultiByte(CP_UTF8, 0, t.data(), int(t.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, t.data(), int(t.size()), out.data(), int(out.size()), nullptr, nullptr);
    return out;
}
inline Bytes sha(const Bytes& data) {
    UCHAR digest[32]{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), ULONG(data.size()), digest, sizeof digest) < 0) throw phx::Error("no checksum");
    return phx::hex({reinterpret_cast<char*>(digest), sizeof digest});
}
inline Bytes slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    Bytes out{std::istreambuf_iterator<char>(f), {}};
    if (!f && !f.eof()) throw phx::Error("file unreadable");
    if (out.empty() && fs::file_size(p)) throw phx::Error("file unreadable");
    return out;
}
inline void store(const fs::path& p, const Bytes& data) {
    auto t = p;
    t += L".tmp";
    {
        std::ofstream f(t, std::ios::binary | std::ios::trunc);
        f.write(data.data(), std::streamsize(data.size()));
        f.flush();
        if (!f) throw phx::Error("file not writable");
    }
    if (!MoveFileExW(t.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING)) throw phx::Error("file not writable");
}
// UI files have no extension. Widgets are named by a GUID, most scenes by a word. Empty for anything else.
inline std::string uiName(const fs::path& p) {
    std::string out;
    for (const wchar_t w : p.filename().wstring()) {
        const auto c = w >= L'A' && w <= L'Z' ? wchar_t(w + 32) : w;
        if (!(c >= L'0' && c <= L'9') && !(c >= L'a' && c <= L'z') && c != L'-' && c != L'_') return {};
        out += char(c);
    }
    return out;
}
inline std::map<std::string, fs::path> uiFiles(const fs::path& root) {
    std::map<std::string, fs::path> out;
    std::error_code e;
    for (fs::directory_iterator it(root / Folder, e), end; !e && it != end; it.increment(e)) {
        std::error_code ignored;
        if (auto n = uiName(it->path()); !n.empty() && it->is_regular_file(ignored)) out[n] = it->path();
    }
    return out;
}

class Overlay {
    struct Mod { std::string id; std::map<std::string, fs::path> files; };
    std::vector<Mod> mods;
    std::set<std::string> merged, known;
    bool done{};
    fs::path maindata, cache;
    std::function<void(const std::string&)> log;
    std::vector<std::string> said; // repeated from the cache, so the log of every start is complete
public:
    static constexpr const char* Version = "0.2.1";
    // The cache stays out of the mod folder: nothing there may differ between two players.
    Overlay(fs::path game, fs::path state, std::function<void(const std::string&)> report) : maindata(std::move(game)), cache(std::move(state)), log(std::move(report)) {}
    void begin() { mods.clear(); merged.clear(); known.clear(); done = false; }
    // An active mod in load order. One selected twice counts at its last place.
    void add(const std::string& id, const fs::path& root) {
        Mod m{id, uiFiles(root)};
        if (m.files.empty()) return;
        if (done) for (const auto& [n, p] : m.files) {
            if (merged.contains(n)) log(id + " loads after UI Merge and replaces the merged file " + n);
            else if (known.contains(n)) log(id + " loads after UI Merge, not merged: " + n);
        }
        std::erase_if(mods, [&](const Mod& x) { return x.id == id; });
        mods.push_back(std::move(m));
    }
    // Called right before the loader lists the files of this mod.
    void finish(const fs::path& own) {
        done = true;
        said.clear();
        const auto target = own / Folder;
        std::map<std::string, Bytes> out;
        Bytes state = Version;
        try {
            std::map<std::string, std::vector<const Mod*>> shared;
            for (const auto& m : mods) for (const auto& f : m.files) { shared[f.first].push_back(&m); known.insert(f.first); }
            // Unchanged input: keep the files of the last start and repeat its messages.
            std::map<std::string, std::vector<Bytes>> data;
            if (!shared.empty()) for (const auto& e : fs::directory_iterator(maindata)) if (e.path().extension() == L".rda")
                state += '\n' + utf8(e.path().filename().native()) + ' ' + std::to_string(e.file_size()) + ' ' + std::to_string(e.last_write_time().time_since_epoch().count());
            for (const auto& [n, who] : shared) for (const auto* m : who) {
                data[n].push_back(slurp(m->files.at(n)));
                state += '\n' + n + ' ' + m->id + ' ' + sha(data[n].back());
            }
            state = "state " + sha(state + '\n' + utf8(own.native()));
            if (reuse(target, state)) return;

            std::set<std::string> wanted;
            for (const auto& [n, versions] : data)
                if (std::ranges::any_of(versions, [&](const Bytes& v) { return v != versions[0]; })) wanted.insert(Prefix + n);
            const auto base = wanted.empty() ? std::map<std::string, std::string>{} : rda::extract(maindata, wanted);
            for (const auto& path : wanted) {
                const auto n = path.substr(strlen(Prefix));
                const auto& who = shared[n];
                std::string ids;
                for (const auto* m : who) ids += (ids.empty() ? "" : ", ") + m->id;
                const auto b = base.find(path);
                if (b == base.end()) {
                    say("not merged, the game has no original: " + n + " of " + ids + ", " + who.back()->id + " wins");
                    continue;
                }
                try {
                    std::vector<phx::Conflict> conflicts;
                    auto result = phx::merge(b->second, data[n], conflicts);
                    phx::load(result); // never hand out what we cannot read ourselves
                    say("merged " + n + " of " + ids + ", conflicts: " + std::to_string(conflicts.size()));
                    for (const auto& c : conflicts) say("conflict in " + n + " (" + c.kind + "), " + who[c.mod]->id + " applied last: " + c.where);
                    if (result != data[n].back()) out[n] = std::move(result);
                } catch (const std::exception& e) {
                    say("not merged (" + std::string(e.what()) + "): " + n + " of " + ids + ", " + who.back()->id + " wins");
                }
            }
            for (const auto& [n, bytes] : out) state += "\nfile " + n + ' ' + sha(bytes);
            if (!data.empty()) warnings(shared, data, out);
            for (const auto& s : said) state += "\nsaid " + s;
        } catch (const std::exception& e) {
            out.clear();
            state.clear();
            log(std::string("failed, nothing merged: ") + e.what());
        }
        try { publish(target, out); } catch (const std::exception& e) {
            log(std::string("failed, nothing merged: ") + e.what());
            merged.clear();
            state.clear();
            try { publish(target, {}); } catch (const std::exception&) { log("old merged files could not be removed: " + utf8(target.native())); }
        }
        try { store(cache, state); } catch (const std::exception&) {} // only costs time at the next start
    }
private:
    void say(std::string line) {
        for (char& c : line) if (static_cast<unsigned char>(c) < ' ') c = ' '; // one message, one line
        log(line);
        said.push_back(std::move(line));
    }
    // Duplicate object GUIDs in the files the game will finally load. Only a message, the game start goes on.
    void warnings(const std::map<std::string, std::vector<const Mod*>>& who, const std::map<std::string, std::vector<Bytes>>& data, const std::map<std::string, Bytes>& out) {
        try {
            guids::Files original, mine;
            for (auto& [path, bytes] : rda::extract(maindata, {}, Prefix)) original[path.substr(strlen(Prefix))] = std::move(bytes);
            for (const auto& [n, versions] : data) mine[n] = out.contains(n) ? out.at(n) : versions.back();
            // A merged file has several mods, only those that bring the GUID are meant.
            const auto owner = [&](const std::string& n, const Bytes& guid) {
                if (!who.contains(n)) return std::string("the game");
                if (!out.contains(n)) return who.at(n).back()->id;
                std::string ids;
                for (size_t i = 0; i < who.at(n).size(); ++i) if (data.at(n)[i].find(guid) != Bytes::npos) ids += (ids.empty() ? "" : ", ") + who.at(n)[i]->id;
                return ids;
            };
            std::vector<std::string> unreadable;
            const auto found = guids::find(original, mine, unreadable);
            for (const auto& s : found) say("WARNING, duplicate GUIDs: " + s.file + " of " + owner(s.file, s.example) + (s.file == s.other ? " uses " + std::to_string(s.count) + " object GUIDs more than once"
                : " has " + std::to_string(s.count) + " object GUIDs in common with " + s.other + " of " + owner(s.other, s.example)) + ", for example " + phx::guidText(s.example));
            if (!found.empty()) say("The game itself may hang on duplicate GUIDs before the title screen. A copied UI file needs new GUIDs for all its objects.");
            for (const auto& n : unreadable) say("GUIDs not checked, file not readable: " + n + " of " + who.at(n).back()->id);
        } catch (const std::exception& e) {
            say(std::string("GUIDs not checked: ") + e.what());
        }
    }
    void publish(const fs::path& target, const std::map<std::string, Bytes>& out) {
        for (const auto& [n, p] : uiFiles(target.parent_path().parent_path().parent_path().parent_path()))
            if (!out.contains(n)) fs::remove(p);
        if (!out.empty()) fs::create_directories(target);
        for (const auto& [n, bytes] : out) { store(target / n, bytes); merged.insert(n); }
    }
    bool reuse(const fs::path& target, const Bytes& state) {
        std::ifstream f(cache, std::ios::binary);
        std::map<std::string, std::string> files;
        std::vector<std::string> before;
        bool same = false;
        for (std::string l; std::getline(f, l);) {
            if (l == state) same = true;
            if (l.starts_with("file ") && l.size() > 5 + 1 + 64) files[l.substr(5, l.size() - 70)] = l.substr(l.size() - 64);
            if (l.starts_with("said ")) before.push_back(l.substr(5));
        }
        const auto present = uiFiles(target.parent_path().parent_path().parent_path().parent_path());
        if (!same || present.size() != files.size()) return false;
        for (const auto& [n, hash] : files) if (!present.contains(n) || sha(slurp(present.at(n))) != hash) return false;
        for (const auto& x : files) merged.insert(x.first);
        for (const auto& s : before) log(s);
        if (!files.empty()) log("unchanged, " + std::to_string(files.size()) + " merged files kept");
        return true;
    }
};
} // namespace overlay
