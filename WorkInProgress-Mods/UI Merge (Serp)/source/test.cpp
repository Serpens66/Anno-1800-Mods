// uimerge_test roundtrip PACK | cases FOLDER | rda MAINDATA PACK | mods MAINDATA TEMP MODFOLDER...
// mods: a whole run with the real archives, the folders in load order. Prints the log.
// PACK and .case files: records of uint32 length and bytes. See out/check.py and out/packs.py.
#include "overlay.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
using namespace phx;
namespace fs = std::filesystem;
static Bytes slurp(const fs::path& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static std::vector<Bytes> readPack(const fs::path& p) {
    const auto b = slurp(p);
    std::vector<Bytes> out;
    for (size_t at = 0; at < b.size();) { const auto n = unpack<uint32_t>(b, at); out.push_back(b.substr(at + 4, n)); at += 4 + n; }
    return out;
}
int main(int argc, char** argv) {
    const std::string mode = argc > 2 ? argv[1] : "";
    size_t good = 0, bad = 0;
    const auto fail = [&](const std::string& what, const char* why) { if (++bad < 10) printf("BAD %s: %s\n", what.c_str(), why); };
    const auto start = std::chrono::steady_clock::now();
    if (mode == "roundtrip") {
        const auto r = readPack(argv[2]);
        for (size_t i = 0; i + 1 < r.size(); i += 2) try {
            if (save(load(r[i + 1])) != r[i + 1]) fail(r[i], "bytes differ");
            else if (Doc(r[i + 1]).finish({}) != r[i + 1]) fail(r[i], "indices differ");
            else ++good;
            // Damaged input must end in an error or a file, never in a crash.
            for (size_t cut : {r[i + 1].size() / 3, r[i + 1].size() - 1}) try { load(std::string_view(r[i + 1]).substr(0, cut)); fail(r[i], "cut file accepted"); } catch (const Error&) {}
            for (unsigned k = 1; k < 9; ++k) { auto x = r[i + 1]; x[x.size() * k / 9] ^= char(0x55); try { Doc d(x); d.finish({}); } catch (const Error&) {} }
        } catch (const std::exception& e) { fail(r[i], e.what()); }
    } else if (mode == "cases") {
        for (const auto& e : fs::directory_iterator(argv[2])) {
            const auto r = readPack(e.path()); // base, mods, wanted result, wanted conflict kinds
            const auto name = e.path().filename().string();
            const auto& want = r[r.size() - 2], &kinds = r.back();
            std::vector<Conflict> report;
            try {
                const auto out = merge(r[0], {r.begin() + 1, r.end() - 2}, report);
                std::string got;
                for (const auto& c : report) got += std::to_string(c.mod) + ' ' + c.kind + '\n';
                if (out != want) fail(name, "result differs"); else if (got != kinds) fail(name, "conflicts differ"); else ++good;
            } catch (const std::exception& x) { if (kinds == "unmergeable") ++good; else fail(name, x.what()); }
        }
    } else if (mode == "rda" && argc > 3) {
        const auto r = readPack(argv[3]);
        std::set<std::string> wanted;
        for (size_t i = 0; i < r.size(); i += 2) wanted.insert("data/ui/studio/generated/" + r[i]);
        try {
            auto found = rda::extract(argv[2], wanted);
            for (size_t i = 0; i < r.size(); i += 2) if (found["data/ui/studio/generated/" + r[i]] == r[i + 1]) ++good; else fail(r[i], "not the same");
        } catch (const std::exception& e) { fail("archives", e.what()); }
    } else if (mode == "mods" && argc > 4) {
        const fs::path temp = argv[3];
        fs::create_directories(temp / "own");
        overlay::Overlay o(argv[2], temp / "state.txt", [&](const std::string& t) { printf("%s\n", t.c_str()); ++good; });
        o.begin();
        for (int i = 4; i < argc; ++i) o.add(fs::path(argv[i]).filename().string(), argv[i]);
        o.finish(temp / "own");
        ++good;
    } else return 2;
    printf("%s: %zu good, %zu bad, %lld ms\n", mode.c_str(), good, bad, std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    return bad || !good;
}
