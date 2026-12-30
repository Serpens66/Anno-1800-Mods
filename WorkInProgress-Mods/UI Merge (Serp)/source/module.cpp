// NativeModBase module. It changes nothing in the game's memory. It only learns
// the active mods while the integrated loader lists their files one by one.
// Audit: Native/Documentation/reverse-engineering/modloader-ui-files-20261230.md
#include "overlay.h"
#include "api.h"
#include "typed_hook.h"
#include <Anno1800Types/catalog.h>
#include <array>
#include <mutex>

namespace {
constexpr const char* OwnId = "zz_UI_Merge_Serp";
const NmbApi* host{};
std::string profile;
std::mutex lock;
std::unique_ptr<overlay::Overlay> work;
void note(const std::string& text) { host->log(("serp.uimerge: " + text + "\r\n").c_str()); }

bool copy(void* to, const void* from, size_t n) noexcept {
    __try { memcpy(to, from, n); return true; } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) { return false; }
}
// The game's std::string and std::wstring: 16 bytes text or pointer, length, capacity.
template<class C> std::basic_string<C> text(const std::array<std::byte, 32>& field) {
    uint64_t size, capacity;
    memcpy(&size, field.data() + 16, 8);
    memcpy(&capacity, field.data() + 24, 8);
    if (size > capacity || size > 32767) throw phx::Error("unexpected mod record");
    std::basic_string<C> out(size_t(size), C{});
    const void* from = field.data();
    if (capacity >= 16 / sizeof(C)) memcpy(&from, field.data(), sizeof from);
    if (!from || !copy(out.data(), from, size_t(size) * sizeof(C))) throw phx::Error("unexpected mod record");
    return out;
}
void onMod(const void* object) {
    using Source = anno1800::catalog::LoaderModSource;
    const auto view = Source::layout.inspect(object, profile.c_str());
    if (!view) return;
    const auto id = text<char>(view->read(Source::idUtf8).value());
    if (view->read(Source::provider).value()) { note(id + " is a ZIP archive, its UI files are not merged"); return; }
    const overlay::fs::path root = overlay::fs::path(text<wchar_t>(view->read(Source::pathWide).value())) / text<wchar_t>(view->read(Source::subPathWide).value());
    if (!root.is_absolute()) throw phx::Error("unexpected mod folder");
    if (id == OwnId) work->finish(root); else work->add(id, root);
}
template<class F> void guarded(F&& f) noexcept {
    try { std::lock_guard guard(lock); f(); }
    catch (const std::exception& e) { try { note(std::string("error: ") + e.what()); } catch (...) {} }
    catch (...) {}
}
uint32_t __cdecl onPass(const NmbEvent*, void*) { guarded([] { work->begin(); }); return NMB_VOTE_NONE; }
void __cdecl onList(NmbFrame* frame, void*) { if (const auto* mod = nmb::object<void>(*frame)) guarded([&] { onMod(mod); }); }

int __cdecl initialize(const NmbApi* api) {
    if (!api || api->size < sizeof(NmbApi) || api->version != NMB_ABI_VERSION) return 0;
    host = api;
    profile = api->host_info()->executable_sha256;
    // Lists the files of one accepted mod. Same address and bytes in both builds, one caller.
    static constexpr const char* builds[]{"b02b7b98761d6138093010b0e01c327c14f904822a4391d2c32a10e27e709535", "c323fd6be31bef2cfd30a80cc6585818ba01e99799dc48e47862ab5a150da1e7"};
    static constexpr uint8_t code[]{0x48,0x89,0x5c,0x24,0x10,0x55,0x56,0x57,0x41,0x56,0x41,0x57,0x48,0x8d,0x6c,0x24,0xc0,0x48,0x81,0xec,0x40,0x01,0,0,
        0x48,0x8b,0xda,0x48,0x8b,0xf1,0x0f,0xb6,0x81,0x90,0,0,0,0x88,0x45,0x70,0x45,0x33,0xff,0x4c,0x89,0xbd,0x80,0};
    if (std::ranges::find(builds, profile) == std::end(builds)) return 0;
    wchar_t exe[32768]{};
    const auto n = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
    if (!n || n >= std::size(exe)) return 0;
    const auto game = overlay::fs::path(exe).parent_path().parent_path().parent_path();
    work = std::make_unique<overlay::Overlay>(game / L"maindata", overlay::fs::temp_directory_path() / L"Anno1800-UI-Merge.txt", note);
    NmbDetour d{};
    d.size = sizeof d;
    d.rva = 0xb9e30;
    d.sha256 = profile.c_str();
    d.bytes = code;
    d.length = sizeof code;
    d.id = "serp.uimerge.list";
    d.signature = NMB_GENERIC;
    d.layout = nmb::signature<void(void*, void*)>();
    d.pointers.read = 1;
    d.before = onList;
    if (!api->begin_group("merge")) return 0;
    return api->submit_group(api->subscribe(NMB_CAP_LOADER_PASS, onPass, nullptr) && api->add_detour(&d));
}
const NmbModule module{sizeof(NmbModule), NMB_ABI_VERSION, NMB_ABI_VERSION, 0, "serp.uimerge", overlay::Overlay::Version, initialize};
} // namespace

extern "C" __declspec(dllexport) const NmbModule* __cdecl NativeModDescribe() { return &module; }
