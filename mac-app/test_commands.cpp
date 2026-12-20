// Engine commands for the macOS build only; the iOS app does not contain them.
//
// "cmd <text>" in the input script (input_script.cpp) queues a command here, which the game's main
// thread runs at the start of its next frame:
//
//   exec <text>            hand <text> to the engine's own command function, as the game's EXEC=
//                          start option does (for example LAUNCHER_CHECKPOINT ID=12)
//   open <map> [checkpoint]  load a map of the discs, as the developers' checkpoint menu does
//                          (for example: open s_bad 3)
//                          Not while "Please insert Disc" is up: the game is still loading behind it.
//   stall <seconds>        hold the main loop, to look for a hang watchdog
//   peek <hex> [words]     print guest memory; a leading * follows a pointer first
//   poke <hex> <hex>       store a word
//   hold <hex> <hex>       store a word every frame ("hold off" ends it)
//
// Addresses belong to default.xex 0.0.0.5 (title 555308B6).

#include "scblacklist_pch.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
std::mutex g_lock;
std::vector<std::string> g_commands;
std::vector<std::pair<std::string, uint32_t>> g_held;

constexpr uint32_t kEngine = 0x83F8ADD4;  // pointer to the game engine; its command interface is at +40
constexpr uint32_t kLog = 0x83E87708;     // pointer to the log the commands print to

bool Readable(uint32_t address) {
  return address % 4 == 0 && ((address >= 0x40000000 && address < 0x80000000) ||
                              (address >= 0x82000000 && address < 0x84200000) ||
                              (address >= 0xA0000000 && address < 0xFFFF0000));
}

// "82770000", "*82770000+e0" or "**82770000+18+40": each * follows one pointer, after which the
// next offset is added. Returns 0 when a pointer on the way is not one.
uint32_t Resolve(uint8_t* base, const std::string& text) {
  size_t stars = text.find_first_not_of('*');
  if (stars == std::string::npos) return 0;
  std::istringstream parts(text.substr(stars));
  std::string part;
  uint32_t at = 0;
  for (size_t i = 0; std::getline(parts, part, '+'); ++i) {
    if (i > 0 && i <= stars) {
      if (!Readable(at)) return 0;
      at = REX_LOAD_U32(at);
    }
    at += static_cast<uint32_t>(std::strtoul(part.c_str(), nullptr, 16));
  }
  return Readable(at) ? at : 0;
}

void Run(PPCContext& ctx, uint8_t* base, const std::string& text) {
  std::istringstream words(text);
  std::string name;
  words >> name;
  if (name == "exec") {
    std::string command;
    std::getline(words >> std::ws, command);
    const uint32_t engine = REX_LOAD_U32(kEngine);
    if (!engine) {
      std::fprintf(stderr, "exec: no engine yet\n");
      return;
    }
    const PPCContext saved = ctx;
    ctx.r1.u64 -= 1024;
    const uint32_t scratch = ctx.r1.u32 + 256;
    command.resize(std::min<size_t>(command.size(), 500));
    for (size_t i = 0; i <= command.size(); ++i) REX_STORE_U8(scratch + i, command.c_str()[i]);
    ctx.r3.u64 = engine + 40;
    ctx.r4.u64 = scratch;
    ctx.r5.u64 = REX_LOAD_U32(kLog);
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(REX_LOAD_U32(engine + 40)));
    const uint32_t result = ctx.r3.u32;
    ctx = saved;
    std::fprintf(stderr, "exec '%s': %u\n", command.c_str(), result);
  } else if (name == "open") {
    // The end of sub_8340DDC0, the developers' "MAP TO LOAD" menu: SetClientTravel on the engine.
    std::string map, checkpoint;
    words >> map >> checkpoint;
    std::transform(map.begin(), map.end(), map.begin(), ::toupper);
    // The streamed maps of both discs: S_ missions and the HUB, D_ co-op and side missions.
    std::string url = (map.starts_with("D_") ? "_Coop\\" : "_Single\\") + map + "\\Stream\\" + map +
                      "_Global_00_strm.unr";
    if (!checkpoint.empty()) url += "?Checkpoint=" + checkpoint;
    const uint32_t engine = REX_LOAD_U32(kEngine);
    const uint32_t client = engine ? REX_LOAD_U32(engine + 68) : 0;
    const uint32_t viewports = client ? REX_LOAD_U32(client + 44) : 0;
    if (!viewports || !REX_LOAD_U32(client + 48)) {
      std::fprintf(stderr, "open: no viewport yet\n");
      return;
    }
    const PPCContext saved = ctx;
    ctx.r1.u64 -= 1024;
    const uint32_t scratch = ctx.r1.u32 + 256;
    url.resize(std::min<size_t>(url.size(), 500));
    for (size_t i = 0; i <= url.size(); ++i) REX_STORE_U8(scratch + i, url.c_str()[i]);
    ctx.r3.u64 = engine;
    ctx.r4.u64 = REX_LOAD_U32(viewports);
    ctx.r5.u64 = scratch;
    ctx.r6.u64 = 0;
    ctx.r7.u64 = 0;
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(REX_LOAD_U32(engine) + 152));
    ctx = saved;
    std::fprintf(stderr, "open %s\n", url.c_str());
  } else if (name == "stall") {
    int seconds = 0;
    words >> seconds;
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    std::fprintf(stderr, "stalled for %d s\n", seconds);
  } else if (name == "peek") {
    std::string where;
    uint32_t count = 16;
    words >> where >> count;
    const uint32_t at = Resolve(base, where);
    if (!at) {
      std::fprintf(stderr, "peek %s: not readable\n", where.c_str());
      return;
    }
    for (uint32_t i = 0; i < count; ++i) {
      if (i % 8 == 0) std::fprintf(stderr, "%speek %08X:", i ? "\n" : "", at + 4 * i);
      std::fprintf(stderr, " %08X", REX_LOAD_U32(at + 4 * i));
    }
    std::fprintf(stderr, "\n");
  } else if (name == "poke" || name == "hold") {
    std::string where, value;
    words >> where >> value;
    if (where == "off") {
      g_held.clear();
      return;
    }
    const uint32_t word = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 16));
    if (name == "hold") {
      g_held.emplace_back(where, word);
    } else if (const uint32_t at = Resolve(base, where)) {
      REX_STORE_U32(at, word);
    }
  }
}
}  // namespace

void RunEngineCommand(const std::string& text) {
  std::lock_guard lock(g_lock);
  g_commands.push_back(text);
}

// Updates the engine's clock. The main loop (sub_825088C0) calls it once per frame, just before the
// engine's tick; other callers (loading screens, waits) are left alone.
REX_EXTERN(__imp__sub_82507870);
REX_HOOK_RAW(sub_82507870) {
  if (static_cast<uint32_t>(ctx.lr) != 0x82508A24) {
    __imp__sub_82507870(ctx, base);
    return;
  }
  std::vector<std::string> commands;
  {
    std::lock_guard lock(g_lock);
    commands.swap(g_commands);
  }
  for (const std::string& text : commands) Run(ctx, base, text);
  for (const auto& [where, word] : g_held) {
    if (const uint32_t at = Resolve(base, where)) REX_STORE_U32(at, word);
  }
  __imp__sub_82507870(ctx, base);
}

// Prints every level URL the engine parses, to learn the names "open" needs.
REX_EXTERN(__imp__sub_827DAD88);
REX_HOOK_RAW(sub_827DAD88) {
  if (const uint32_t text = ctx.r4.u32; text >= 0x1000) {
    std::string url;
    for (uint32_t i = 0; i < 300; ++i) {
      const char c = static_cast<char>(REX_LOAD_U8(text + i));
      if (!c) break;
      url += c;
    }
    std::fprintf(stderr, "url %s\n", url.c_str());
  }
  __imp__sub_827DAD88(ctx, base);
}
