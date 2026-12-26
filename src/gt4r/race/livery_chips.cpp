#include "gt4r/race/livery_chips.h"

#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/formats/db/specdb.h"
#include "gt4r/race/car_liveries.h"
#include "gt4r/race/car_spec.h"

#include "base/config.h"
#include "base/file.h"
#include "base/log.h"
#include "formats/model/gltf.h"
#include "formats/png_reader.h"
#include "formats/texture_pack.h"
#include "race/custom_paints.h"
#include "vfs/vfs.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

namespace gt4r::race {

namespace {

constexpr int kVersion = 1;  // of what is worked out: a cache of another is not used
constexpr int kGrid = 256;   // a picture is read at this many places each way
constexpr size_t kCells = size_t(kGrid) * kGrid;

int channel(u32 c, int k) { return int((c >> (8 * k)) & 0xFF); }
int brightest(u32 c) { return std::max({channel(c, 0), channel(c, 1), channel(c, 2)}); }

struct Lab {
    float l = 0, a = 0, b = 0;
    float chroma() const { return std::hypot(a, b); }
    bool black() const { return l < 15 && chroma() < 15; }
    bool light() const { return l > 70 && chroma() < 8; }
};

// CIE L*a*b* (D65) of an sRGB color (parts 0..255).
Lab lab_of(const std::array<double, 3>& c) {
    double lin[3];
    for (int k = 0; k < 3; ++k) {
        const double v = c[size_t(k)] / 255;
        lin[k] = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    }
    const auto f = [](double x) { return x > 0.008856 ? std::cbrt(x) : 7.787 * x + 16.0 / 116; };
    const double x = f((0.4124 * lin[0] + 0.3576 * lin[1] + 0.1805 * lin[2]) / 0.9505), y = f(0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2]),
                 z = f((0.0193 * lin[0] + 0.1192 * lin[1] + 0.9505 * lin[2]) / 1.089);
    return {float(116 * y - 16), float(500 * (x - y)), float(200 * (y - z))};
}

// How far apart two colors look, lightness counted less: a color's shades on the body are one color.
float distance(const Lab& x, const Lab& y) {
    const float l = 0.6f * (x.l - y.l), a = x.a - y.a, b = x.b - y.b;
    return std::sqrt(l * l + a * a + b * b);
}

// `x` is a darker shade of `y`: the same hue.
bool shade_of(const Lab& x, const Lab& y) {
    const float cx = x.chroma(), cy = y.chroma();
    return cx > 15 && cy > 15 && x.l < y.l && (x.a * y.a + x.b * y.b) / (cx * cy) > 0.94f; // (within 20 degrees)
}

std::vector<u32> main_colors(const std::vector<u32>& look, const std::vector<float>& weight, const std::vector<bool>& skip) {
    // The colors in bins of 16 steps a part, each bin at the mean of its colors.
    std::vector<double> mass(4096, 0);
    std::vector<std::array<double, 3>> sum(4096, {0, 0, 0});
    double total = 0;
    for (size_t i = 0; i < look.size(); ++i) {
        if (skip[i]) continue;
        const u32 c = look[i];
        const size_t bin = size_t(channel(c, 0) >> 4) << 8 | size_t(channel(c, 1) >> 4) << 4 | size_t(channel(c, 2) >> 4);
        mass[bin] += double(weight[i]), total += double(weight[i]);
        for (int k = 0; k < 3; ++k) sum[bin][size_t(k)] += double(weight[i]) * channel(c, k);
    }
    if (!(total > 0)) return {};
    struct Bin {
        std::array<double, 3> color;
        Lab lab;
        double left;
    };
    std::vector<Bin> bins;
    for (size_t b = 0; b < mass.size(); ++b)
        if (mass[b] > total * 3e-4) {
            const std::array<double, 3> mean{sum[b][0] / mass[b], sum[b][1] / mass[b], sum[b][2] / mass[b]};
            bins.push_back({mean, lab_of(mean), mass[b]});
        }
    std::stable_sort(bins.begin(), bins.end(), [](const Bin& x, const Bin& y) { return x.left > y.left; });
    // The color with the most of the body near it, then the next of what is left.
    std::vector<u32> out;
    std::vector<Lab> taken;
    std::optional<u32> white; // on a black car, when no other color of its is found
    for (int round = 0; round < 8 && out.size() < 3; ++round) {
        size_t center = 0;
        double most = 0;
        for (size_t i = 0, tried = 0; i < bins.size() && tried < 64; ++i) {
            if (!(bins[i].left > 0)) continue;
            ++tried;
            double around = 0;
            for (const Bin& b : bins)
                if (b.left > 0 && distance(b.lab, bins[i].lab) < 18) around += b.left;
            if (around > most) most = around, center = i;
        }
        const double share = most / total;
        if (share < 0.03) break;
        // Shown: the most common of them, as it is on the body rather than a mean of its shades.
        const Lab middle = bins[center].lab;
        size_t shown = center;
        for (size_t i = 0; i < bins.size(); ++i)
            if (distance(bins[i].lab, middle) < 18 && bins[i].left > bins[shown].left) shown = i;
        const Lab c = bins[shown].lab;
        float apart = 1e9f;
        bool shade = false;
        for (const Lab& t : taken) apart = std::min(apart, distance(c, t)), shade = shade || shade_of(c, t);
        bool take = true;
        if (!taken.empty()) {
            const bool accent = share >= 0.03 && apart >= 45 && taken.size() < 2 && c.chroma() >= 35;
            take = !shade && ((share >= 0.12 && apart >= 24) || accent);
            if (c.black()) take = take && taken.size() < 2 && share >= 0.14;              // (else shadows and vents)
            else if (c.chroma() < 8 && c.l <= 70 && share < 0.25) take = false;           // (a gray: a white's shadows, bare parts)
        }
        const bool spare = !take && c.light() && taken.size() == 1 && taken[0].black() && !white;
        if (take || spare) {
            // As the lit car shows it: the light on it is half again as bright as the pictures are drawn, up to white.
            const std::array<double, 3>& color = bins[shown].color;
            const double top = std::max({color[0], color[1], color[2], 1.0}), lift = std::max(1.0, std::min(1.5, 245 / top));
            u32 rgb = 0;
            for (int k = 0; k < 3; ++k) rgb |= u32(std::lround(color[size_t(k)] * lift)) << (8 * k);
            if (take) out.push_back(rgb), taken.push_back(c);
            else white = rgb;
        }
        for (Bin& b : bins)
            if (distance(b.lab, c) < 24 || distance(b.lab, middle) < 18) b.left = 0;
    }
    if (out.size() == 1 && white) out.push_back(*white);
    return out;
}

// A picture at the grid's places.
std::vector<u32> sampled(u32 width, u32 height, const std::vector<u32>& rgba) {
    std::vector<u32> out(kCells, 0);
    if (!width || !height || rgba.size() < size_t(width) * height) return out;
    for (int y = 0; y < kGrid; ++y)
        for (int x = 0; x < kGrid; ++x)
            out[size_t(y) * kGrid + size_t(x)] = rgba[(size_t(y) * 2 + 1) * height / (2 * kGrid) * width + (size_t(x) * 2 + 1) * width / (2 * kGrid)];
    return out;
}

// The grid's places a body's triangles take of a picture.
std::vector<bool> used_places(const std::vector<gt3r::GlbLiveryTexture::Triangle>& triangles) {
    std::vector<bool> out(kCells, false);
    const auto mark = [&](int x, int y) { out[size_t(((y % kGrid) + kGrid) % kGrid) * kGrid + size_t(((x % kGrid) + kGrid) % kGrid)] = true; };
    for (const gt3r::GlbLiveryTexture::Triangle& t : triangles) {
        float px[3], py[3];
        bool good = true;
        for (int k = 0; k < 3; ++k) {
            px[k] = t.uv[k][0] * kGrid - 0.5f, py[k] = t.uv[k][1] * kGrid - 0.5f;
            good = good && std::fabs(px[k]) < 1e6f && std::fabs(py[k]) < 1e6f; // (false for a NaN)
        }
        if (!good) continue;
        mark(int(std::lround((px[0] + px[1] + px[2]) / 3)), int(std::lround((py[0] + py[1] + py[2]) / 3)));
        const float area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
        const int x0 = int(std::ceil(std::min({px[0], px[1], px[2]}))), x1 = int(std::floor(std::max({px[0], px[1], px[2]})));
        const int y0 = int(std::ceil(std::min({py[0], py[1], py[2]}))), y1 = int(std::floor(std::max({py[0], py[1], py[2]})));
        if (area == 0 || x1 - x0 > 4 * kGrid || y1 - y0 > 4 * kGrid) continue; // (a picture tiled that often is no livery's)
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                bool inside = true;
                for (int k = 0; k < 3 && inside; ++k) {
                    const int n = (k + 1) % 3;
                    const float side = (px[n] - px[k]) * (float(y) - py[k]) - (py[n] - py[k]) * (float(x) - px[k]);
                    inside = area > 0 ? side >= 0 : side <= 0;
                }
                if (inside) mark(x, y);
            }
    }
    return out;
}

// What is worked out for a car: everything a thread needs, read from the database beforehand.
struct Job {
    struct Look {
        int pick = 0;   // the paint choice it is the chip of
        int finish = 0; // the paint under it
        std::vector<std::pair<u64, std::string>> pictures; // by key
    };
    std::string label; // lower case
    std::string glb;   // the body of its own ("": a body of the disc's)
    std::vector<std::array<float, 3>> paints; // its [paints]
    std::vector<int> base;   // paint choices shown by the body's own pictures
    std::vector<Look> looks; // the liveries
    u64 key = 0;
};
using Chips = std::map<int, std::vector<u32>>; // by paint choice

struct Picture {
    u64 area = 0;
    std::vector<u32> cells;
};

std::optional<Picture> read_picture(const std::string& path) {
    const std::optional<Bytes> data = gt3r::read_host_file(path);
    if (!data) return std::nullopt;
    try {
        const gt3r::PngImage png = gt3r::decode_png(*data, gt3r::texture_pack::Pack::kMaxSide);
        return Picture{u64(png.width) * png.height, sampled(png.width, png.height, png.rgba)};
    } catch (const std::exception& e) {
        LOG_WARN("Livery chip: %s: %s", path.c_str(), e.what());
        return std::nullopt;
    }
}

u32 over(u32 top, u32 under) {
    const u32 a = top >> 24;
    u32 out = 0;
    for (int k = 0; k < 3; ++k) out |= ((u32(channel(top, k)) * a + u32(channel(under, k)) * (255 - a) + 127) / 255) << (8 * k);
    return out;
}

Chips work_out(const Job& job) {
    Chips out;
    std::vector<std::map<u64, Picture>> pictures;
    for (const Job::Look& l : job.looks) {
        std::map<u64, Picture>& p = pictures.emplace_back();
        for (const auto& [key, path] : l.pictures)
            if (std::optional<Picture> r = read_picture(path)) p.emplace(key, std::move(*r));
    }
    if (job.glb.empty()) {
        // On a body of the disc's: the pictures by themselves, each livery alone.
        for (size_t i = 0; i < job.looks.size(); ++i) {
            std::vector<u32> cells;
            std::vector<float> weight;
            for (const auto& [key, p] : pictures[i])
                for (u32 c : p.cells)
                    if ((c >> 24) >= 0x80) cells.push_back(c & 0xFFFFFFu), weight.push_back(float(p.area) / float(kCells));
            if (std::vector<u32> c = look_colors({cells}, weight).front(); !c.empty()) out[job.looks[i].pick] = std::move(c);
        }
        return out;
    }
    const std::optional<Bytes> glb = gt3r::read_host_file(job.glb);
    if (!glb) return out;
    // The body's pictures in each paint a livery goes over, and what of them the body uses.
    struct Surface {
        std::vector<bool> used;
        u64 area = 0;
        std::map<int, std::vector<u32>> in_paint;
    };
    std::map<u64, Surface> body;
    std::set<int> finishes{0};
    for (const Job::Look& l : job.looks) finishes.insert(l.finish);
    for (const int f : finishes) {
        std::optional<std::array<float, 3>> paint;
        if (size_t(f) < job.paints.size()) paint = job.paints[size_t(f)];
        for (const gt3r::GlbLiveryTexture& t : gt3r::glb_livery_textures(*glb, paint)) {
            const bool covered = std::any_of(pictures.begin(), pictures.end(), [&](const auto& p) { return p.count(t.key) != 0; });
            if (!covered && (!t.paint || t.blank)) continue;
            Surface& s = body[t.key];
            if (s.used.empty()) s.used = used_places(t.triangles), s.area = u64(t.width) * t.height;
            s.in_paint[f] = sampled(t.width, t.height, t.rgba);
        }
    }
    std::vector<std::vector<u32>> looks(job.looks.size() + 1);
    std::vector<float> weight;
    for (auto& [key, s] : body) {
        for (const auto& p : pictures)
            if (const auto it = p.find(key); it != p.end()) s.area = std::max(s.area, it->second.area);
        for (size_t c = 0; c < kCells; ++c) {
            if (!s.used[c]) continue;
            weight.push_back(float(s.area) / float(kCells));
            looks[0].push_back(s.in_paint.begin()->second[c] & 0xFFFFFFu);
            for (size_t i = 0; i < job.looks.size(); ++i) {
                const auto own = s.in_paint.find(job.looks[i].finish);
                const u32 under = (own == s.in_paint.end() ? s.in_paint.begin() : own)->second[c];
                const auto it = pictures[i].find(key);
                looks[i + 1].push_back(it == pictures[i].end() ? under & 0xFFFFFFu : over(it->second.cells[c], under));
            }
        }
    }
    const std::vector<std::vector<u32>> colors = look_colors(looks, weight);
    if (!colors[0].empty())
        for (const int pick : job.base) out[pick] = colors[0];
    for (size_t i = 0; i < job.looks.size(); ++i)
        if (!colors[i + 1].empty()) out[job.looks[i].pick] = colors[i + 1];
    return out;
}

// The cache: a line a car, "<its key> <choice>=RRGGBB,RRGGBB ...".
std::map<u64, Chips> read_cache(const std::string& path) {
    std::map<u64, Chips> out;
    const std::optional<Bytes> data = path.empty() ? std::nullopt : gt3r::read_host_file(path);
    if (!data) return out;
    for (std::string_view line : gt3r::split(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()), '\n')) {
        const std::vector<std::string_view> parts = gt3r::split(gt3r::trim(line), ' ');
        if (parts.empty() || parts[0].size() != 16) continue;
        char* end = nullptr;
        const std::string key(parts[0]);
        const u64 k = std::strtoull(key.c_str(), &end, 16);
        if (*end) continue;
        Chips& chips = out[k];
        for (size_t i = 1; i < parts.size(); ++i)
            if (const size_t eq = parts[i].find('='); eq != std::string_view::npos)
                if (std::vector<u32> c = parse_chip(parts[i].substr(eq + 1)); !c.empty()) chips[std::atoi(std::string(parts[i].substr(0, eq)).c_str())] = std::move(c);
    }
    return out;
}

void write_cache(const std::string& path, const std::map<u64, Chips>& cache) {
    if (path.empty()) return;
    std::string text;
    for (const auto& [key, chips] : cache) {
        char b[24];
        std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(key));
        text += b;
        for (const auto& [pick, colors] : chips) {
            text += " " + std::to_string(pick) + "=";
            for (size_t i = 0; i < colors.size(); ++i) text += (i ? "," : "") + gt3r::race::rgb_text(colors[i]).substr(1);
        }
        text += "\n";
    }
    if (!gt3r::write_host_file(path, ByteSpan(reinterpret_cast<const u8*>(text.data()), text.size()))) LOG_WARN("Livery chips: could not save %s", path.c_str());
}

// FNV-1a over what the chips of a car are worked out from.
u64 key_of(const Job& job) {
    u64 h = 0xCBF29CE484222325ull;
    const auto add = [&h](const std::string& s) {
        for (char c : s) h = (h ^ u8(c)) * 0x100000001B3ull;
        h = (h ^ 0xFFu) * 0x100000001B3ull;
    };
    const auto file = [&](const std::string& path) { add(path), add(std::to_string(gt3r::host_file_mtime(path).value_or(0))); };
    add(std::to_string(kVersion)), add(job.label);
    if (!job.glb.empty()) file(job.glb);
    for (const auto& p : job.paints)
        for (float v : p) add(std::to_string(v));
    for (int b : job.base) add(std::to_string(b));
    for (const Job::Look& l : job.looks) {
        add(std::to_string(l.pick) + "/" + std::to_string(l.finish));
        for (const auto& [key, path] : l.pictures) file(path);
    }
    return h;
}

std::string folder_of(const std::string& path) {
    const size_t at = path.find_last_of("/\\");
    return at == std::string::npos ? std::string(".") : path.substr(0, at);
}

} // namespace

std::vector<u32> parse_chip(std::string_view value) {
    std::vector<u32> out;
    size_t at = 0;
    while (out.size() < 4) {
        while (at < value.size() && (value[at] == ' ' || value[at] == '\t' || value[at] == ',' || value[at] == '\r')) ++at;
        size_t end = at;
        while (end < value.size() && value[end] != ' ' && value[end] != '\t' && value[end] != ',' && value[end] != ';' && value[end] != '\r') ++end;
        const std::optional<u32> c = gt3r::race::parse_rgb(value.substr(at, end - at));
        if (!c) break;
        out.push_back(*c);
        at = end;
    }
    return out;
}

std::array<u32, 4> colored_chip(const std::array<u32, 4>& under, const std::vector<u32>& colors) {
    if (colors.empty()) return under;
    std::array<u32, 4> out{};
    for (size_t i = 0; i < colors.size() && i < out.size(); ++i) out[i] = 0x1000000u | (colors[i] & 0xFFFFFFu);
    out[0] |= under[0] & 0x2000000u;
    return out;
}

std::vector<std::vector<u32>> look_colors(const std::vector<std::vector<u32>>& looks, const std::vector<float>& weight) {
    std::vector<bool> skip(weight.size(), false);
    if (looks.size() > 1) {
        double total = 0, skipped = 0;
        for (size_t i = 0; i < weight.size(); ++i) {
            bool dark = true, same = true;
            int lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0};
            for (const std::vector<u32>& l : looks) {
                dark = dark && brightest(l[i]) < 0x38;
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], channel(l[i], k)), hi[k] = std::max(hi[k], channel(l[i], k));
            }
            for (int k = 0; k < 3; ++k) same = same && hi[k] - lo[k] <= 8 && hi[k] < 0x70;
            skip[i] = dark || same;
            total += double(weight[i]);
            if (skip[i]) skipped += double(weight[i]);
        }
        if (skipped > 0.9 * total) skip.assign(weight.size(), false); // (a black car in every one of them)
    }
    std::vector<std::vector<u32>> out;
    for (const std::vector<u32>& l : looks) out.push_back(main_colors(l, weight, skip));
    return out;
}

struct LiveryChips::Impl {
    std::string cache_file;
    std::vector<std::string> errors;
    std::map<std::string, Chips> given; // the mods' own (only read once made)

    std::mutex mutex;
    std::condition_variable changed;
    std::map<std::string, Chips> done;
    std::set<std::string> pending; // the cars of `jobs`, and the one being worked out
    std::deque<Job> jobs;
    bool stop = false;
    std::map<u64, Chips> cache; // the thread's alone once it runs
    std::thread thread;

    void run() {
        for (;;) {
            Job job;
            {
                std::lock_guard lock(mutex);
                if (stop || jobs.empty()) return;
                job = std::move(jobs.front());
                jobs.pop_front();
            }
            Chips chips;
            try {
                chips = work_out(job);
                cache[job.key] = chips;
                write_cache(cache_file, cache);
            } catch (const std::exception& e) {
                LOG_WARN("Livery chips of %s: %s", job.label.c_str(), e.what());
            }
            {
                std::lock_guard lock(mutex);
                done[job.label] = std::move(chips);
                pending.erase(job.label);
            }
            changed.notify_all();
        }
    }
};

LiveryChips::LiveryChips(db::SpecDb& db, const gt3r::race::CustomPaints& paints, const gt3r::Vfs& vfs, std::string cache_file)
    : impl_(std::make_unique<Impl>()) {
    Impl& s = *impl_;
    s.cache_file = std::move(cache_file);
    s.cache = read_cache(s.cache_file);
    const auto problem = [&s](const std::string& e) {
        LOG_WARN("Livery chips: %s", e.c_str());
        s.errors.push_back(e);
    };
    // [chips] of each mod's mod.ini, by the paint's name.
    std::map<std::string, std::map<std::string, std::vector<u32>>> of_mod;
    for (const gt3r::ModInfo& m : vfs.mods()) {
        if (!m.active() || m.cars.empty()) continue;
        const std::optional<gt3r::IniDocument> ini = gt3r::IniDocument::load(m.root + "/mod.ini");
        const gt3r::IniDocument::Section* section = ini ? ini->find("chips") : nullptr;
        if (!section) continue;
        for (const auto& [name, value] : section->entries)
            if (std::vector<u32> c = parse_chip(value); !c.empty()) of_mod[m.id][gt3r::to_lower(name)] = std::move(c);
            else problem(m.id + ": [chips] " + name + ": one to four #RRGGBB, not '" + value + "'");
    }
    std::set<std::string> cars;
    for (const std::string& label : db.mod_cars().labels()) cars.insert(gt3r::to_lower(label));
    for (const db::CarEntry& c : db.cars())
        if (!paints.of(gt3r::to_lower(c.label)).empty()) cars.insert(gt3r::to_lower(c.label));
    for (const std::string& label : cars) {
        const db::ModCarDef* def = db.mod_cars().def(label);
        if (def)
            if (const auto names = of_mod.find(def->mod); names != of_mod.end())
                for (size_t i = 0; i < def->paints.size(); ++i)
                    if (const auto it = names->second.find(gt3r::to_lower(def->paints[i].first)); it != names->second.end()) s.given[label][int(i)] = it->second;
        const std::vector<gt3r::race::CustomPaint>& liveries = paints.of(label);
        const int n = paints.disc_count(label);
        Job job;
        job.label = label;
        bool wanted = false;
        for (size_t k = 0; k < liveries.size(); ++k) {
            const gt3r::race::CustomPaint& l = liveries[k];
            if (!l.listed()) break;
            const int pick = n + int(k);
            if (const std::optional<gt3r::IniDocument> ini = gt3r::IniDocument::load(l.file))
                if (const std::optional<std::string> value = ini->get("livery", "chip")) {
                    if (std::vector<u32> c = parse_chip(*value); !c.empty()) s.given[label][pick] = std::move(c);
                    else problem(l.id + ": chip: one to four #RRGGBB, not '" + *value + "'");
                }
            if (!l.pictures) continue;
            job.looks.push_back({pick, l.finish, gt3r::texture_pack::pictures_in(folder_of(l.file))});
            wanted = wanted || !s.given[label].count(pick);
        }
        if (job.looks.empty()) continue;
        if (def && !def->model_path(false, 0).empty()) {
            job.glb = def->model_path(false, 0);
            for (const auto& [name, c] : def->paints) job.paints.push_back({c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f});
            // A single white paint is a livery drawn in the body's own pictures.
            if (def->paints.size() == 1 && def->paints[0].second == std::array<u8, 3>{255, 255, 255}) {
                job.base.push_back(0);
                wanted = wanted || !s.given[label].count(0);
            }
        }
        if (!wanted) continue;
        job.key = key_of(job);
        if (const auto it = s.cache.find(job.key); it != s.cache.end()) {
            s.done[label] = it->second;
            continue;
        }
        s.pending.insert(label);
        s.jobs.push_back(std::move(job));
    }
    if (!s.jobs.empty()) s.thread = std::thread([&s] { s.run(); });
}

LiveryChips::~LiveryChips() {
    {
        std::lock_guard lock(impl_->mutex);
        impl_->stop = true;
    }
    if (impl_->thread.joinable()) impl_->thread.join();
}

std::vector<u32> LiveryChips::of(const std::string& car, int pick) const {
    Impl& s = *impl_;
    const std::string label = gt3r::to_lower(car);
    if (const auto it = s.given.find(label); it != s.given.end())
        if (const auto c = it->second.find(pick); c != it->second.end()) return c->second;
    std::unique_lock lock(s.mutex);
    if (s.pending.count(label)) {
        // (the next to be worked out)
        if (const auto j = std::find_if(s.jobs.begin(), s.jobs.end(), [&](const Job& x) { return x.label == label; }); j != s.jobs.end())
            std::rotate(s.jobs.begin(), j, j + 1);
        s.changed.wait(lock, [&] { return !s.pending.count(label); });
    }
    if (const auto it = s.done.find(label); it != s.done.end())
        if (const auto c = it->second.find(pick); c != it->second.end()) return c->second;
    return {};
}

const std::vector<std::string>& LiveryChips::errors() const { return impl_->errors; }

namespace {
std::shared_ptr<const LiveryChips> g_chips;
}

void set_livery_chips(std::shared_ptr<const LiveryChips> chips) { g_chips = std::move(chips); }

std::vector<u32> livery_chip(const std::string& label, int pick) { return g_chips ? g_chips->of(label, pick) : std::vector<u32>{}; }

} // namespace gt4r::race
