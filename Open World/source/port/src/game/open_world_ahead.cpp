// Open World: the next town's pictures, read and unpacked before he gets there, so that the town starts in a moment.
#include "open_world.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "data/data_read.hpp"
#include "platform/png_image.hpp"

namespace dc::platform {
void PngDecodeCacheRoom(std::size_t bytes); // png_image.cpp (open_world.patch): what its cache may hold, 0: as ever
}

namespace dc::data::model_gltf {
bool RebuildAhead(std::string_view folder); // model_gltf.cpp (open_world.patch): one more of its models; false: none left
}

namespace dc::game::openworld {

namespace {

constexpr std::size_t kRoom = std::size_t{768} << 20; // a town's pictures are 200 to 300 MB unpacked

std::set<std::string>    read;       // the pictures read since this map began to load, but for a town's own
int                      ahead = -1; // the town being made ready
std::vector<std::string> files;      // what of it is still to be read
std::vector<std::string> lists;      // every town's lists of pictures

struct Parcel {
    std::vector<std::uint8_t> png;
    std::string               path, name; // name: what the game calls it, if the season changes it
    int                       season = 0;
};
std::map<std::string, std::string> called; // the names of the pictures read ahead

// The Seasons mod (patches/with): the season `name` out of `document` shows now (0: as it is), and that made ready.
int  SeasonAhead(const std::string &name, const std::string &document) { return (void)name, (void)document, 0; }
void SeasonReady(const Parcel &parcel, std::vector<std::uint8_t> &&rgba, int w, int h) { (void)parcel, (void)rgba, (void)w, (void)h; }
void SeasonForget() {}

struct Work {
    std::mutex                            mutex;
    std::condition_variable               more;
    std::deque<Parcel>                    pictures;
    std::vector<std::thread>              hands;
    bool                                  quit = false;
};
Work &work = *new Work; // never freed: the game may quit while they work

void Unpack(Parcel parcel) {
    std::lock_guard lock(work.mutex);
    work.pictures.push_back(std::move(parcel));
    work.more.notify_one();
    if (work.hands.size() < 2) {
        work.hands.emplace_back([] {
            for (;;) {
                Parcel                    parcel;
                std::vector<std::uint8_t> rgba;
                {
                    std::unique_lock lock(work.mutex);
                    work.more.wait(lock, [] { return !work.pictures.empty() || work.quit; });
                    if (work.quit) {
                        return;
                    }
                    parcel = std::move(work.pictures.front());
                    work.pictures.pop_front();
                }
                int w = 0, h = 0;
                const bool open = dc::platform::PngDecodeRgba(parcel.png, w, h, rgba); // into its cache
                if (open && parcel.season != 0) {
                    SeasonReady(parcel, std::move(rgba), w, h);
                }
            }
        });
    }
}

} // namespace

void LoadBegins() {
    read.clear();
    lists.clear();
    for (std::string &path : dc::data::DataReadListFiles()) { // a while's work: here, not on the way
        if (path.starts_with("textures/gedit/") && path.ends_with(".json")) {
            lists.push_back(std::move(path));
        }
    }
    LandStart(); // with the title already: it is done by the time he has picked a save
}

void AheadQuit() {
    {
        std::lock_guard lock(work.mutex);
        work.quit = true;
    }
    work.more.notify_all();
    for (std::thread &hand : work.hands) {
        hand.join();
    }
}

void PictureRead(const std::string &path) {
    if (!path.starts_with("textures/gedit/e") && !path.starts_with("textures/gedit/s5")) {
        read.insert(path);
    }
}

void Ahead(const Place &town) {
    if (ahead != town.map) {
        ahead = town.map;
        dc::platform::PngDecodeCacheRoom(kRoom);
        files.assign(read.begin(), read.end());
        const std::string folder = std::string("textures/gedit/") + town.folder + "/";
        for (const std::string &path : lists) {
            if (path.starts_with(folder) && (path.find('/', folder.size()) == std::string::npos || path.starts_with(folder + "chara/"))) {
                files.push_back(path);
            }
        }
    }
    const bool some = !files.empty();
    // Read on the game's own thread, as all its files are; a little each frame.
    const auto began = std::chrono::steady_clock::now();
    while (!files.empty() && std::chrono::steady_clock::now() - began < std::chrono::milliseconds(1)) {
        const std::string path = std::move(files.back());
        files.pop_back();
        std::vector<std::uint8_t> data;
        if (!dc::data::DataReadReadFile(path, data)) {
            continue;
        }
        if (path.ends_with(".png")) {
            Parcel parcel{.png = std::move(data), .path = path};
            if (const auto it = called.find(path); it != called.end()) {
                parcel.name = it->second;
                parcel.season = SeasonAhead(parcel.name, path.substr(0, path.rfind('_')) + ".json");
            }
            Unpack(std::move(parcel));
            continue;
        }
        const auto json = nlohmann::json::parse(data.begin(), data.end(), nullptr, false);
        if (!json.is_object()) {
            continue;
        }
        for (const auto &entry : json.value("entries", nlohmann::json::array())) {
            for (const auto &picture : entry.value("pictures", nlohmann::json::array())) {
                for (const auto &level : picture.value("levels", nlohmann::json::array())) {
                    const std::string png = level.is_string() ? path.substr(0, path.rfind('/') + 1) + level.get<std::string>() : std::string();
                    if (!png.empty() && std::ranges::find(files, png) == files.end()) {
                        files.push_back(png);
                        called[png] = entry.value("name", "");
                    }
                }
            }
        }
    }
    if (files.empty()) {
        dc::data::model_gltf::RebuildAhead(std::string("gedit/") + town.folder + "/");
    }
    if (some && files.empty() && std::getenv("KZ_WORLD_LOG") != nullptr) {
        std::fprintf(stderr, "openworld: %d read ahead\n", ahead);
    }
}

void AheadDone() {
    if (ahead >= 0) {
        ahead = -1;
        files.clear(), called.clear();
        SeasonForget();
        {
            std::lock_guard lock(work.mutex);
            work.pictures.clear();
        }
        dc::platform::PngDecodeCacheRoom(0);
    }
}

} // namespace dc::game::openworld
