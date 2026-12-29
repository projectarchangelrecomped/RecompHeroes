// customreplacements\ next to the executable: the player's own images in place of the recomp's.
// A PNG with the folder and name of one of ours (assets/pak in the repository, save the HD words and the letter sheets,
// which stand for textures and fonts of the game) is shown instead of it, at our size:
// what is drawn, and what it costs, does not depend on the size of the player's file. Whatever is wrong with a file,
// ours is used and the log says why, once. The folder is read when the game starts and never written to.
// For players: docs/customreplacements.md
#include "background.h"
#include "platform.h"
#include "runtime.h"

#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <new>

namespace gxruntime::gxcore {
void bleed_transparent(std::vector<uint8_t>& rgba, uint32_t width, uint32_t height, int passes);
}

namespace sh {
namespace {

constexpr uint32_t kLargestSide = 4096;
constexpr uintmax_t kLargestFile = 64u << 20;
constexpr int kDeepestFolder = 2;    // menu\buttons
constexpr int kUnknownNamed = 20;    // files that replace nothing: how many the log names

struct Image {
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
};

struct Replacement {
    std::string ours;  // the name of our image in the .pak
    std::filesystem::path file;
    std::mutex mutex;
    bool refused = false;  // the file is no good: ours
    Image icon;            // a button's, kept ready: they appear in the middle of a stage
};

std::filesystem::path Folder() { return plat::ExeDir() / "customreplacements"; }

// The name both sides are matched by: any case and without the extension, to tell a player whose image is not a PNG.
std::string Key(const std::filesystem::path& name) {
    std::string key = plat::LowerUtf8(std::filesystem::path(name).replace_extension());
    std::replace(key.begin(), key.end(), '\\', '/');
    return key;
}

bool IsIcon(const std::string& name) { return name.rfind("menu/buttons/", 0) == 0; }

std::map<std::string, Replacement> FindReplacements() {
    std::map<std::string, Replacement> found;
    if (plat::HasEnv("SH_NO_CUSTOM"))  // automated tests
        return found;
    std::map<std::string, std::string> ours;
    int unknown = 0;
    std::error_code ec, bad;
    using Walk = std::filesystem::recursive_directory_iterator;
    for (Walk it(Folder(), std::filesystem::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (it.depth() >= kDeepestFolder)
            it.disable_recursion_pending();
        const std::string extension = plat::LowerUtf8(it->path().extension());
        static constexpr std::array kImages = {".png", ".jpg", ".jpeg", ".bmp", ".webp", ".tga", ".dds"};
        if (!it->is_regular_file(bad) || std::find(kImages.begin(), kImages.end(), extension) == kImages.end())
            continue;
        if (ours.empty())
            for (const std::string& name : OwnImageNames())
                ours[Key(name)] = name;
        const std::filesystem::path name = it->path().lexically_relative(Folder());
        const auto same = ours.find(Key(name));
        if (same != ours.end() && extension == ".png") {
            Replacement& r = found[same->first];
            r.ours = same->second;
            r.file = it->path();
        } else if (++unknown <= kUnknownNamed) {
            Log("customreplacements: %s not used: %s", plat::Utf8(name).c_str(),
                same != ours.end() ? "only PNG files are" : "none of our images has that folder and name");
        }
    }
    if (unknown > kUnknownNamed)
        Log("customreplacements: %d more files not used", unknown - kUnknownNamed);
    if (!found.empty())
        Log("customreplacements: %zu images", found.size());
    return found;
}

std::map<std::string, Replacement>& Replacements() {
    static auto& all = *new auto(FindReplacements());  // never destroyed: the thread below may outlive the game's end
    return all;
}

uint32_t BigEndian(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

// A whole PNG without its colour profiles (each system applies them in its own way: ours have none), or empty.
std::vector<uint8_t> PlainPng(const std::vector<uint8_t>& file) {
    static constexpr uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (file.size() < sizeof kSignature || std::memcmp(file.data(), kSignature, sizeof kSignature) != 0)
        return {};
    std::vector<uint8_t> png(file.begin(), file.begin() + sizeof kSignature);
    // Each chunk: size of its data, type, data, checksum.
    for (size_t at = sizeof kSignature; file.size() - at >= 12;) {
        const size_t size = size_t(BigEndian(&file[at])) + 12;
        if (size > file.size() - at)
            break;
        if (SDL_crc32(0, &file[at + 4], size - 8) != BigEndian(&file[at + size - 4]))  // damaged: Windows would show it
            break;
        const std::string type(file.begin() + at + 4, file.begin() + at + 8);
        if (type != "gAMA" && type != "cHRM" && type != "iCCP" && type != "sRGB")
            png.insert(png.end(), file.begin() + at, file.begin() + at + size);
        if (type == "IEND")
            return png;
        at += size;
    }
    return {};
}

// `from` samples of a line in `to`: between two when it grows, the mean of all it covers when it shrinks.
struct Mix {
    uint32_t first;
    std::vector<float> weights;
};
std::vector<Mix> Mixes(uint32_t from, uint32_t to) {
    std::vector<Mix> mixes(to);
    const float step = float(from) / float(to), reach = std::max(1.f, step);
    for (uint32_t i = 0; i < to; ++i) {
        const float centre = (float(i) + 0.5f) * step - 0.5f;
        const int first = std::max(0, int(std::ceil(centre - reach)));
        const int last = std::min(int(from) - 1, int(std::floor(centre + reach)));
        float sum = 0.f;
        for (int s = first; s <= last; ++s)
            mixes[i].weights.push_back(1.f - std::abs(float(s) - centre) / reach), sum += mixes[i].weights.back();
        for (float& weight : mixes[i].weights)
            weight /= sum;
        mixes[i].first = uint32_t(first);
    }
    return mixes;
}

void Resize(Image& image, uint32_t w, uint32_t h) {
    if (image.w == w && image.h == h)
        return;
    const std::vector<Mix> across = Mixes(image.w, w), down = Mixes(image.h, h);
    std::vector<float> rows(size_t(w) * image.h * 4);  // the new width, the old height; colour times alpha
    for (uint32_t y = 0; y < image.h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            float* to = &rows[(size_t(y) * w + x) * 4];
            const uint8_t* from = &image.rgba[(size_t(y) * image.w + across[x].first) * 4];
            for (const float weight : across[x].weights) {
                const float alpha = weight * from[3];
                to[0] += from[0] * alpha, to[1] += from[1] * alpha, to[2] += from[2] * alpha, to[3] += alpha;
                from += 4;
            }
        }
    image.rgba.assign(size_t(w) * h * 4, 0);
    image.w = w, image.h = h;
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            float sum[4] = {};
            for (size_t i = 0; i < down[y].weights.size(); ++i)
                for (int c = 0; c < 4; ++c)
                    sum[c] += rows[((down[y].first + i) * w + x) * 4 + c] * down[y].weights[i];
            uint8_t* to = &image.rgba[(size_t(y) * w + x) * 4];
            for (int c = 0; c < 3 && sum[3] > 0.f; ++c)
                to[c] = uint8_t(std::min(255.f, sum[c] / sum[3] + 0.5f));
            to[3] = uint8_t(std::min(255.f, sum[3] + 0.5f));
        }
}

std::string Size(uint32_t w, uint32_t h) { return std::to_string(w) + "x" + std::to_string(h); }

// The player's image at the size of ours. Empty, or why it cannot be used.
std::string ReadReplacement(const Replacement& r, Image& image) {
    std::error_code ec;
    const uintmax_t bytes = std::filesystem::file_size(r.file, ec);
    if (!ec && bytes > kLargestFile)
        return "the file is over 64 MB";
    std::ifstream in(r.file, std::ios::binary);
    if (!in)
        return "it cannot be opened";
    const std::vector<uint8_t> png =
        PlainPng({std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
    constexpr size_t kWidthAt = 16, kHeightAt = 20;  // in every PNG: the first chunk is its size
    if (png.size() < kHeightAt + 4)
        return "it is not a whole PNG file";
    const uint32_t w = BigEndian(&png[kWidthAt]), h = BigEndian(&png[kHeightAt]);
    if (w > kLargestSide || h > kLargestSide)
        return "it is " + Size(w, h) + ", over " + Size(kLargestSide, kLargestSide);
    Image ours;
    if (!PakImage(r.ours, ours.rgba, ours.w, ours.h))
        return "ours cannot be read";
    // The same shape, give or take one part in fifty.
    const uint64_t a = uint64_t(w) * ours.h, b = uint64_t(h) * ours.w;
    if ((std::max(a, b) - std::min(a, b)) * 50 > std::max(a, b))
        return "it is " + Size(w, h) + " and ours is " + Size(ours.w, ours.h) + ": not the same shape";
    if (!DecodePng(png, image.rgba, image.w, image.h) || image.w != w || image.h != h)
        return "the image is damaged";
    Resize(image, ours.w, ours.h);
    gxruntime::gxcore::bleed_transparent(image.rgba, image.w, image.h, 4);  // no dark rim where it is filtered
    return {};
}

bool Load(Replacement& r, Image& image) {
    std::lock_guard lock(r.mutex);
    if (r.refused)
        return false;
    if (!r.icon.rgba.empty()) {
        image = r.icon;
        return true;
    }
    std::string why;
    try {
        why = ReadReplacement(r, image);
    } catch (const std::bad_alloc&) {
        why = "there is no memory for it";
    }
    if (!why.empty()) {
        r.refused = true;
        Log("customreplacements: %s not used: %s", r.ours.c_str(), why.c_str());
        return false;
    }
    if (IsIcon(r.ours))
        r.icon = image;
    return true;
}

}  // namespace

bool ReplacementLoad(const std::string& name, std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h) {
    std::map<std::string, Replacement>& all = Replacements();
    if (all.empty())
        return false;
    const auto it = all.find(Key(plat::PathFromUtf8(name)));
    Image image;
    if (it == all.end() || !Load(it->second, image))
        return false;
    rgba = std::move(image.rgba);
    w = image.w, h = image.h;
    return true;
}

void ReplacementsInit() {
    std::error_code ec;
    std::filesystem::create_directories(Folder(), ec);
    std::map<std::string, Replacement>& all = Replacements();
    if (std::none_of(all.begin(), all.end(), [](const auto& r) { return IsIcon(r.second.ours); }))
        return;
    RunBackground("iconos de customreplacements", [&all] {
        Image image;
        for (auto& [key, r] : all)
            if (IsIcon(r.ours))
                Load(r, image);
    });
}

}  // namespace sh
