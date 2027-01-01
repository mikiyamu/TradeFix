// Everything tied to one exact Gathering Storm core: addresses (module offsets),
// expected bytes and structure offsets. After a game update this is the file to
// revisit. Until then an unknown core is left alone, see patch.cpp.
//
// GameCore_XP2_FinalRelease.dll, Windows x64, game 1.0.12.74, Steam build 26595377.
#pragma once
#include <cstddef>
#include <cstdint>

namespace game {
constexpr wchar_t kCoreName[] = L"GameCore_XP2_FinalRelease.dll";
constexpr std::uint32_t kTimestamp = 0x6af3bcb5;

// Code this mod edits or imitates. It contains no relocations, so the bytes in
// memory equal the bytes on disk wherever Windows maps the module.
struct Range { std::uint32_t begin, end; };
constexpr Range kChecked[] = {
    {0x057970, 0x059400},  // path search: lists, children, GeneratePath, CopyPath
    {0x3921C0, 0x393570},  // trade callbacks and both TestPath functions
    {0xB61730, 0xB61760},  // hex direction tables
};
constexpr std::uint64_t kCheckedHash = 0x4b27b4df045d5005;

constexpr std::uint32_t kGeneratePath = 0x058000;
// The only two `call GeneratePath` instructions used for trade routes.
constexpr std::uint32_t kTradeCalls[] = {0x39345B, 0x39351A};
// Unused int3 bytes between two functions, room for a 12-byte jump.
constexpr std::uint32_t kPadding = 0x393563;
constexpr std::size_t kPaddingSize = 13;

// What TradeFix V4 (TradeFix/filepatch.py) changed in this code on disk.
struct Edit { std::uint32_t at; std::uint8_t original[5], v4[5]; };
constexpr Edit kV4Edits[] = {
    {0x39345B, {0xE8, 0xA0, 0x4B, 0xCC, 0xFF}, {0xE8, 0xE0, 0xCB, 0x8C, 0x00}},
    {0x39351A, {0xE8, 0xE1, 0x4A, 0xCC, 0xFF}, {0xE8, 0x21, 0xCB, 0x8C, 0x00}},
    {0x0589B9, {0x41, 0x0F, 0xB7, 0x46, 0x34}, {0xE9, 0x42, 0x77, 0xC0, 0x00}},
};

// Lookups used by the harbor rule.
constexpr std::uint32_t kGetMap = 0x044D40;            // () -> map
constexpr std::uint32_t kPlotIsWater = 0x060820;       // (plot) -> bool
constexpr std::uint32_t kFindDistrict = 0x043030;      // (reference) -> district
constexpr std::uint32_t kDistrictInfo = 0x1916C0;      // (district) -> database row
constexpr std::uint32_t kDistrictCity = 0x191570;      // (district) -> owning city

// Search object (Pathfinder::Instance).
constexpr int kCostSelf = 0x40, kCost = 0x48;          // price of one step
constexpr int kValidSelf = 0x50, kValid = 0x58;        // may this step be taken
constexpr int kCountSelf = 0x80, kCount = 0x88;        // number of tunnel exits
constexpr int kExitSelf = 0x90, kExit = 0x98;          // one tunnel exit
constexpr int kUser = 0xC0;
constexpr int kWidth = 0xC8, kHeight = 0xCC;
constexpr int kOriginX = 0xD0, kOriginY = 0xD4, kTargetX = 0xD8, kTargetY = 0xDC;
constexpr int kWrapX = 0xE4, kWrapY = 0xE5, kAborted = 0xE9;
constexpr int kResult = 0x108;                         // last node of the path
constexpr int kColumns = 0x128;                        // Node* per map column
constexpr int kAnyLand = 0x1A2;                        // 0: Casa da India land limit
constexpr int kInitialRange = 0x1A4, kLandRange = 0x1A8;
constexpr int kWaterRange = 0x1AC, kArrivalRange = 0x1B0;
constexpr int kMemoFrom = 0x1B8, kMemoTo = 0x1C0;      // step the next two belong to
constexpr int kRangeLeft = 0x1C8, kRefilled = 0x1CC;
constexpr int kScratchSize = 0x15;                     // kMemoFrom .. kRefilled

// One map tile inside a search object.
struct Node {
    Node* parent;
    std::uint8_t lists_and_costs[0x20];
    std::int32_t range;                                // movement left, 256 per tile
    std::int32_t extra;                                // copied to the path, 0 for trade
    std::int16_t x, y;
    std::uint8_t other[0x24];
};
static_assert(sizeof(Node) == 0x58 && offsetof(Node, range) == 0x28 &&
              offsetof(Node, x) == 0x30);
}  // namespace game
