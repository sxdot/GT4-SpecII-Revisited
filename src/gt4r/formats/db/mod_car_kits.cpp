#include "gt4r/formats/db/mod_car_kits.h"

#include "base/config.h"
#include "game/data/mod_car_dealer.h"

#include <algorithm>
#include <cctype>

namespace gt4r::db {

namespace {

using gt3r::to_lower;

std::vector<std::string> words_of(const std::string& name) {
    std::vector<std::string> out;
    std::string w;
    for (char c : name + " ") {
        if (c != ' ') w += c;
        else if (!w.empty()) out.push_back(std::move(w)), w.clear();
    }
    return out;
}

// A name less the words [from, to), and those words.
std::pair<std::string, std::string> split_name(const std::vector<std::string>& w, size_t from, size_t to) {
    std::string rest, kit;
    for (size_t i = 0; i < w.size(); ++i) {
        std::string& s = i >= from && i < to ? kit : rest;
        s += (s.empty() ? "" : " ") + w[i];
    }
    return {rest, kit};
}

// How a name may be a kit's: the car's name and the kit's, the likelier first.
std::vector<std::pair<std::string, std::string>> kit_names(const std::string& name) {
    std::vector<std::pair<std::string, std::string>> out;
    const std::vector<std::string> w = words_of(name);
    for (size_t i = 0; i < w.size(); ++i) {
        if (to_lower(w[i]) != "kit") continue;
        const auto short_word = [](const std::string& s) {
            return s.size() <= 2 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c); });
        };
        if (i + 1 < w.size() && short_word(w[i + 1])) out.push_back(split_name(w, i, i + 2)); // "Kit B"
        if (i > 0) out.push_back(split_name(w, i - 1, i + 1));                                // "Race Kit"
        if (i > 1) out.push_back(split_name(w, i - 2, i + 1));                                // "Wide Body Kit"
    }
    return out;
}

} // namespace

KitGroups kit_groups(const std::vector<const ModCarDef*>& cars, const std::function<bool(const std::string&)>& known) {
    std::map<std::string, const ModCarDef*> by_label;
    std::map<std::string, std::string> by_name; // maker, year and name -> the label
    const auto key = [](const ModCarDef& d, const std::string& name) {
        return gt3r::data::maker_match_key(d.maker) + "\t" + (d.year ? std::to_string(*d.year) : std::string()) + "\t" + to_lower(name);
    };
    for (const ModCarDef* d : cars)
        if (d && d->for_sale) by_label[d->label] = d, by_name.emplace(key(*d, d->name), d->label);

    // Each kit's car and the kit's name.
    std::map<std::string, KitChoice> of;
    for (const auto& [label, d] : by_label) {
        const std::string asked = to_lower(d->kit_of);
        if (asked == "none") continue;
        if (!asked.empty()) {
            if (asked != label && (by_label.count(asked) || (known && known(asked)))) of[label] = KitChoice{asked, d->kit.empty() ? d->name : d->kit};
            continue;
        }
        for (const auto& [base, kit] : kit_names(d->name)) {
            const auto it = by_name.find(key(*d, base));
            if (it == by_name.end() || it->second == label) continue;
            of[label] = KitChoice{it->second, d->kit.empty() ? kit : d->kit};
            break;
        }
    }

    KitGroups out;
    for (const auto& [label, kit] : of) {
        // (a kit of a kit is one of the car under both; files that name each other round stay on their own)
        std::string base = kit.label;
        size_t steps = 0;
        for (auto it = of.find(base); it != of.end() && steps <= of.size(); it = of.find(base)) base = it->second.label, ++steps;
        if (steps > of.size() || base == label) continue;
        out[base].push_back(KitChoice{label, kit.name});
    }
    for (auto& [base, kits] : out) {
        const auto lettered = [](const KitChoice& k) { return to_lower(k.name).rfind("kit ", 0) == 0; };
        std::stable_sort(kits.begin(), kits.end(), [&](const KitChoice& a, const KitChoice& b) {
            return lettered(a) != lettered(b) ? lettered(a) : to_lower(a.name) < to_lower(b.name);
        });
        const auto it = by_label.find(base);
        kits.insert(kits.begin(), KitChoice{base, it != by_label.end() && !it->second->kit.empty() ? it->second->kit : std::string("Stock")});
    }
    return out;
}

} // namespace gt4r::db
