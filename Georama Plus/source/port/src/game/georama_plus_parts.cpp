// nlohmann comes before the game headers, whose macros it trips on.
#include "platform/native_config.hpp"

// Georama Plus mod: part kinds 24-39 of each town (retail stops at 24).
//
// - What a plot is (model, cell grid): gedit/eNN/mapinfo_plus.cfg, read after the town's mapinfo.cfg with the
//   same commands (editmapscript.cpp, patches/georama_plus_cap.patch).
// - How many the player may place, its picture and name: gedit/eNN/georama_plus.json
//   {"parts": [{"plot": 24, "max": 10, "stackable": 0, "picture": 0, "name": 0, "kind": 0, "image": "..."}]}.
//   The player has these parts from the start (no Atla to find). "name" numbers the town's messages as retail
//   parts do (meswin.system 1000 + town * 200 + name); the menu's description of a part named 120-135 is
//   meswin.system's message 20 after its name (retail keeps descriptions in atrames.bin, which lang files can't
//   add to). "image": a PNG in the data drawn as its menu picture in place of the picture sheet's cell.
// - A prop's model: a part record of its own, gedit/eNN/<name>.pts (tools/make_props.py), for a BLD_PARTS name
//   the town's scene.scn doesn't have.
// - The player's progress on them and where they stand: georama_plus.json beside each save slot, written and read
//   with the quests' file (quest/host.cpp), so the save keeps only retail plots and still loads without the mod.

#include "georama_plus.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <fstream>
#include <memory>
#include <print>
#include <string>
#include <system_error>
#include <vector>

#include "data/data_read.hpp"
#include "editpartsdata.hpp"
#include "gfx/gfx.hpp"
#include "platform/png_image.hpp"
#include "render/draw2d.hpp"
#include "text/textwipe.hpp"
#include "platform/files.hpp"
#include "platform/paths.hpp"
#include "platform/vfs.hpp"
#include "savedata.hpp"

namespace dc::game {

namespace {

using Json = nlohmann::json;

constexpr const char *kSaveFile = "georama_plus.json";
constexpr int         kSaveSchema = 1;
constexpr int         kTowns = 6;

struct Town {
    bool                                                read = false; // its georama_plus.json was looked for
    std::array<EDIT_PARTS_ATRA, kGeoramaExtraPlots>     atra{};
    std::array<SV_EDIT_PARTS_INFO, kGeoramaExtraPlots>  info{};
    std::array<std::string, kGeoramaExtraPlots>         image; // menu picture (a PNG in the data), or none
    std::vector<SV_GRD_PART>                            placed;
};

std::array<Town, kTowns> g_towns;

void Report(std::string_view where, std::string_view message) {
    std::println(stderr, "georama plus: {}: {}", where, message);
}

EDIT_PARTS_ATRA EmptyAtra() {
    EDIT_PARTS_ATRA atra{};
    atra.tex_no = -1;
    atra.msg_no = -1;

    for (EDIT_CHIP_ATTACH_DATA &element : atra.elements) {
        element.id = -1;
        element.required_element = -1;
        element.npc_no = -1;

        for (char *&name : element.names) {
            name = const_cast<char *>("");
        }
    }

    return atra;
}

SV_EDIT_PARTS_INFO FreshInfo() {
    SV_EDIT_PARTS_INFO info{};
    info.obtained = 1; // the mod's parts need no Atla
    return info;
}

// The town's part definitions, read once.
Town &TownData(int georama) {
    Town &town = g_towns[georama];

    if (town.read) {
        return town;
    }

    town.read = true;
    town.atra.fill(EmptyAtra());
    const std::string path = std::format("gedit/e0{}/georama_plus.json", georama + 1);
    auto              mount = vfs::Base();

    if (!mount) {
        mount = vfs::OpenDirectory(PathsDataRoot());
    }

    std::vector<std::uint8_t> bytes;

    if (!vfs::Read(vfs::Find(mount, path), bytes, 1 << 20)) {
        return town; // no extra parts in this town
    }

    const Json root = Json::parse(bytes.begin(), bytes.end(), nullptr, false);
    const auto parts = root.is_object() ? root.find("parts") : root.end();

    if (!root.is_object() || parts == root.end() || !parts->is_array()) {
        Report(path, "expected {\"parts\": [...]}; no extra parts");
        return town;
    }

    for (const Json &part : *parts) {
        const int plot = part.is_object() ? part.value("plot", -1) : -1;

        if (plot < kGeoramaRetailPlots || plot >= kGeoramaPlots) {
            Report(path, std::format("a part's plot must be {}-{}; skipped", kGeoramaRetailPlots, kGeoramaPlots - 1));
            continue;
        }

        EDIT_PARTS_ATRA &atra = town.atra[plot - kGeoramaRetailPlots];
        atra.max = std::clamp(part.value("max", 1), 0, 99);
        atra.stackable = part.value("stackable", 0);
        atra.tex_no = part.value("picture", 0);
        atra.msg_no = part.value("name", 0);
        atra.kind = part.value("kind", 0);
        town.image[plot - kGeoramaRetailPlots] = part.value("image", std::string());
        std::println("georama plus: {} part {} (up to {})", path, plot, atra.max);
    }

    return town;
}

bool ValidTown(int georama) {
    return georama >= 0 && georama < kTowns;
}

} // namespace

unsigned int *GeoramaPlusPartArchive(const char *name) {
    std::string_view part = name != nullptr ? std::string_view(name) : std::string_view();

    if (const auto slash = part.rfind('/'); slash != std::string_view::npos) {
        part.remove_prefix(slash + 1); // the map script's CD folder, as SearchPTS drops it
    }

    if (part.size() < 4 || part.size() > 15 || !part.starts_with('e')) {
        return nullptr;
    }

    const std::string path = std::format("gedit/{}/{}.pts", part.substr(0, 3), part);

    if (!data::DataFileExists(path)) {
        return nullptr;
    }

    // The loader edits a record in place, as it does the town's scene.scn, so it is read anew for every load.
    // shortcut: one buffer per name, so a prop may stand in one plot only (the props each have their own name).
    struct alignas(64) Block {
        std::uint8_t bytes[64];
    };
    static std::map<std::string, std::vector<Block>, std::less<>> records;
    std::vector<Block> &record = records[std::string(part)];
    // the reader fills whole 2048-byte disc sectors, so the buffer is rounded up to one
    const std::size_t size = (static_cast<std::size_t>(data::DataFileSize(path)) + 2047) / 2048 * 2048;

    if (record.size() * sizeof(Block) < size) {
        record.assign((size + sizeof(Block) - 1) / sizeof(Block), Block{});
    }

    int read = static_cast<int>(size);

    if (!data::DataReadLoadFile(path, record.data(), &read) || read <= 0) {
        Report(path, "can't be read");
        return nullptr;
    }

    static const bool log = std::getenv("KZ_GEORAMA_PLUS_LOG") != nullptr;

    if (log) {
        std::println(stderr, "georama plus: {} read ({} bytes)", path, read);
    }

    return reinterpret_cast<unsigned int *>(record.data());
}

bool GeoramaPlusDrawPicture(int georama, int plot, int x, int y, int alpha) {
    if (!ValidTown(georama) || plot < kGeoramaRetailPlots || plot >= kGeoramaPlots) {
        return false;
    }

    const std::string &image = TownData(georama).image[plot - kGeoramaRetailPlots];

    if (image.empty()) {
        return false;
    }

    struct Picture {
        gfx::TextureHandle texture = gfx::kNullTexture;
        float              width = 0.0f;
        float              height = 0.0f;
    };
    static std::map<std::string, Picture, std::less<>> pictures; // made once, kept for the session
    auto made = pictures.find(image);

    if (made == pictures.end()) {
        Picture                   picture;
        std::vector<std::uint8_t> png;
        std::vector<std::uint8_t> rgba;
        int                       width = 0;
        int                       height = 0;

        if (data::DataReadReadFile(image, png) && platform::PngDecodeRgba(png, width, height, rgba) && width > 0 && height > 0) {
            gfx::TextureDesc desc;
            desc.width = static_cast<std::uint32_t>(width);
            desc.height = static_cast<std::uint32_t>(height);
            picture.texture = gfx::CreateTexture(desc);

            if (picture.texture != gfx::kNullTexture) {
                gfx::UpdateTextureNow(picture.texture, 0, 0, 0, desc.width, desc.height, rgba.data());
            }

            picture.width = static_cast<float>(width);
            picture.height = static_cast<float>(height);
        } else {
            Report(image, "can't be read as a PNG; the picture sheet's cell is drawn");
        }

        made = pictures.emplace(image, picture).first;
    }

    if (made->second.texture == gfx::kNullTexture) {
        return false;
    }

    // The sheet's cell is 84 square; the PS2's 0x80 is full colour and full opacity.
    const float          rows = render::draw2d::RowScale();
    const float          left = static_cast<float>(x);
    const float          right = static_cast<float>(x + 0x54);
    const float          top = static_cast<float>(y) * rows;
    const float          bottom = static_cast<float>(y + 0x54) * rows;
    const float          w = made->second.width;
    const float          h = made->second.height;
    const auto           a = static_cast<std::uint8_t>(std::clamp(alpha, 0, 0xFF));
    gfx::Vertex2D        quad[4] = {render::draw2d::Vertex(left, top, 0.0f, 0.0f, 0.0f, 0x80, 0x80, 0x80, a),
                                    render::draw2d::Vertex(right, top, 0.0f, w, 0.0f, 0x80, 0x80, 0x80, a),
                                    render::draw2d::Vertex(right, bottom, 0.0f, w, h, 0x80, 0x80, 0x80, a),
                                    render::draw2d::Vertex(left, bottom, 0.0f, 0.0f, h, 0x80, 0x80, 0x80, a)};
    gfx::TextureBinding binding;
    binding.texture = made->second.texture;
    text::textwipe::Draw2D(gfx::Primitive::Quads, quad, binding, render::draw2d::SpriteState());
    render::draw2d::RestoreTestZbuf();
    return true;
}

EDIT_PARTS_ATRA *GeoramaPlusExtraAtra(int georama, int plot) {
    if (!ValidTown(georama) || plot < kGeoramaRetailPlots || plot >= kGeoramaPlots) {
        return nullptr;
    }

    return &TownData(georama).atra[plot - kGeoramaRetailPlots];
}

SV_EDIT_PARTS_INFO *GeoramaPlusExtraInfo(int georama, int plot) {
    if (!ValidTown(georama) || plot < kGeoramaRetailPlots || plot >= kGeoramaPlots) {
        return nullptr;
    }

    return &g_towns[georama].info[plot - kGeoramaRetailPlots];
}

void GeoramaPlusExtraPlacedClear(int georama) {
    if (ValidTown(georama)) {
        g_towns[georama].placed.clear();
    }
}

void GeoramaPlusExtraPlacedAdd(int georama, const SV_GRD_PART &record) {
    if (ValidTown(georama)) {
        g_towns[georama].placed.push_back(record);
    }
}

std::span<const SV_GRD_PART> GeoramaPlusExtraPlaced(int georama) {
    if (!ValidTown(georama)) {
        return {};
    }

    return g_towns[georama].placed;
}

void GeoramaPlusNewGame() {
    for (Town &town : g_towns) {
        town.info.fill(FreshInfo());
        town.placed.clear();
    }
}

namespace {

// What georama_plus.json holds: the extra parts' progress and placements of every town.
Json ToJson() {
    Json towns = Json::array();

    for (int georama = 0; georama < kTowns; georama++) {
        const Town &town = g_towns[georama];
        Json        parts = Json::object();

        for (int i = 0; i < kGeoramaExtraPlots; i++) {
            const SV_EDIT_PARTS_INFO &info = town.info[i];
            const SV_EDIT_PARTS_INFO  fresh = FreshInfo();

            if (std::memcmp(&info, &fresh, sizeof(info)) == 0) {
                continue; // untouched: the load starts it fresh anyway
            }

            Json elements = Json::array();

            for (s16 enabled : info.element_enabled) {
                elements.push_back(enabled);
            }

            parts[std::to_string(i + kGeoramaRetailPlots)] = {
                {"obtained", info.obtained},
                {"done",     info.completion_flags},
                {"placed",   info.placed},
                {"stock",    info.stock},
                {"elements", elements},
            };
        }

        Json placed = Json::array();

        for (const SV_GRD_PART &record : town.placed) {
            placed.push_back({record.part_id, record.rot_y, record.pos_x, record.pos_y, record.pos_z});
        }

        towns.push_back({
            {"parts",  parts },
            {"placed", placed},
        });
    }

    return {
        {"schema_version", kSaveSchema},
        {"towns",          towns      },
    };
}

// Every town's extra parts from root (as ToJson makes it), fresh first; where names the source in a report.
void FromJson(const Json &root, std::string_view where) {
    GeoramaPlusNewGame();
    const auto towns = root.is_object() ? root.find("towns") : root.end();

    if (!root.is_object() || root.value("schema_version", 0) != kSaveSchema || towns == root.end() || !towns->is_array()) {
        Report(where, "not a Georama Plus file; the extra parts start again");
        return;
    }

    for (int georama = 0; georama < kTowns && georama < static_cast<int>(towns->size()); georama++) {
        const Json &source = (*towns)[georama];
        Town       &town = g_towns[georama];

        if (!source.is_object()) {
            continue;
        }

        if (const auto parts = source.find("parts"); parts != source.end() && parts->is_object()) {
            for (const auto &[key, part] : parts->items()) {
                const int plot = std::atoi(key.c_str());

                if (plot < kGeoramaRetailPlots || plot >= kGeoramaPlots || !part.is_object()) {
                    continue;
                }

                SV_EDIT_PARTS_INFO &info = town.info[plot - kGeoramaRetailPlots];
                info.obtained = static_cast<s16>(part.value("obtained", 1));
                info.completion_flags = part.value("done", 0);
                info.placed = static_cast<s16>(part.value("placed", 0));
                info.stock = static_cast<s16>(part.value("stock", 0));

                if (const auto elements = part.find("elements"); elements != part.end() && elements->is_array()) {
                    for (std::size_t e = 0; e < elements->size() && e < std::size(info.element_enabled); e++) {
                        info.element_enabled[e] = static_cast<s16>((*elements)[e].is_number_integer() ? (*elements)[e].get<int>() : 0);
                    }
                }
            }
        }

        if (const auto placed = source.find("placed"); placed != source.end() && placed->is_array()) {
            for (const Json &record : *placed) {
                if (!record.is_array() || record.size() != 5 || !record[0].is_number_integer()) {
                    continue;
                }

                const int plot = record[0].get<int>();

                if (plot < kGeoramaRetailPlots || plot >= kGeoramaPlots) {
                    continue;
                }

                town.placed.push_back({static_cast<s16>(plot), static_cast<s16>(record[1].get<int>()), record[2].get<float>(),
                                       record[3].get<float>(), record[4].get<float>()});
            }
        }
    }
}

} // namespace

void GeoramaPlusSaveFile(const std::filesystem::path &save_directory) {
    const std::string           text = ToJson().dump(1);
    const std::filesystem::path file = save_directory / kSaveFile;

    if (FilesWrite(file, text.data(), text.size(), true) != FilesResult::kWritten) {
        Report(file.string(), "could not be written");
    }
}

void GeoramaPlusLoadFile(const std::filesystem::path &save_directory) {
    const std::filesystem::path file = save_directory / kSaveFile;
    std::ifstream               stream(file, std::ios::binary);

    if (!stream) {
        GeoramaPlusNewGame(); // a save from before the mod: every extra part fresh
        return;
    }

    FromJson(Json::parse(stream, nullptr, false), file.string());
}

void GeoramaPlusDeleteFile(const std::filesystem::path &save_directory) {
    std::error_code error;
    std::filesystem::remove(save_directory / kSaveFile, error);
}

namespace {
// Fresh extra parts before any save is loaded or a game started.
const bool g_fresh = (GeoramaPlusNewGame(), true);
} // namespace

} // namespace dc::game
