// Splinter Cell: Blacklist: game-specific host code.
//
// Every address belongs to default.xex 0.0.0.5 (title 555308B6). Disc 1 (media 054F5A57) and
// Disc 2 (media 5E86F600) carry the same executable under different encryption keys; both
// translate to identical code, so one build runs either disc.

#include "scblacklist_pch.h"

#include <sched.h>
#include <time.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <system_error>
#include <unordered_set>

#include <rex/filesystem/file_system.h>
#include <rex/filesystem/mount.h>
#include <rex/kernel/title_paths.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>

#include "game_fixes.h"

// The XDK Direct3D library waits for the GPU (ring buffer space, fences) in loops that call
// sub_8253F8E8 with a wait record its callers set up (+0 device, +4 reason, +20 start timebase).
// It pauses with 32 db16cyc instructions, checks for a GPU hang, and returns 1 to keep waiting.
// The pause translates to nothing, so a waiting thread would spin a whole core. A check that says
// "keep waiting" yields during the first millisecond of a wait, so short waits end as soon as the
// GPU catches up, and sleeps 0.1 ms at a time after that.
REX_EXTERN(__imp__sub_8253F8E8);
REX_HOOK_RAW(sub_8253F8E8) {
  using Clock = std::chrono::steady_clock;
  thread_local u32 wait_record = 0;
  thread_local u32 wait_started_tb = 0;
  thread_local Clock::time_point wait_started;
  const u32 record = ctx.r3.u32;
  __imp__sub_8253F8E8(ctx, base);
  if (ctx.r3.u32 == 0) {
    return;
  }
  const u32 started_tb = REX_LOAD_U32(record + 20);
  const auto now = Clock::now();
  if (record != wait_record || started_tb != wait_started_tb) {
    wait_record = record;
    wait_started_tb = started_tb;
    wait_started = now;
  }
  if (now - wait_started < std::chrono::milliseconds(1)) {
    sched_yield();
  } else {
    const timespec pause = {0, 100000};
    nanosleep(&pause, nullptr);
  }
}

// Reads an occlusion query's result: calls D3DQuery::GetData (sub_83227E30) until it stops
// answering S_FALSE, "not ready", and returns the pixel count. The renderer's worker does this
// while it draws, and in some scenes it spun a whole core waiting for the GPU. This version does
// the same and rests between two polls: it yields for the first 0.2 ms, then sleeps 50 us at a
// time. A result that is already there costs nothing extra.
REX_EXTERN(__imp__sub_83227E30);
REX_HOOK_RAW(sub_832A4348) {
  using Clock = std::chrono::steady_clock;
  const PPCContext saved = ctx;
  const u32 device = ctx.r3.u32;
  const u32 query = ctx.r4.u32;
  ctx.r1.u64 -= 112;
  REX_STORE_U32(ctx.r1.u32, saved.r1.u32);
  const u32 data = ctx.r1.u32 + 80;
  REX_STORE_U32(data, 0xFFFFFFFFu);
  Clock::time_point started;
  for (u32 polls = 0;; ++polls) {
    ctx.r3.u64 = device;
    ctx.r4.u64 = query;
    ctx.r5.u64 = data;
    ctx.r6.u64 = 4;
    ctx.r7.u64 = 1;  // D3DGETDATA_FLUSH
    __imp__sub_83227E30(ctx, base);
    if (ctx.r3.s32 != 1) {
      break;
    }
    if (polls == 0) {
      started = Clock::now();
    }
    if (Clock::now() - started < std::chrono::microseconds(200)) {
      sched_yield();
    } else {
      const timespec pause = {0, 50000};
      nanosleep(&pause, nullptr);
    }
  }
  const u32 result = REX_LOAD_U32(data);
  ctx = saved;
  ctx.r3.u64 = result;
}

// Thread names. The game creates threads running and names them at once from outside (sub_83599508,
// the SetThreadName exception through RaiseException, sub_834D1F70). In the runtime a new thread
// stores its own first name before it enters guest code; when both happen at the same moment, the
// same string is freed twice and the app aborts. That was seen once in about 50 starts on the Mac.
// Names only serve debuggers, so one that arrives before the thread has reached its XAPI entry
// (sub_834E0850) is dropped. Thread numbers are never used twice.
namespace {
std::mutex g_thread_lock;
std::unordered_set<u32> g_started_threads;
}  // namespace

REX_EXTERN(__imp__sub_834E0850);
REX_HOOK_RAW(sub_834E0850) {
  const u32 thread = REX_LOAD_U32(ctx.r13.u32 + 256);
  {
    std::lock_guard guard(g_thread_lock);
    g_started_threads.insert(REX_LOAD_U32(thread + 332));
  }
  __imp__sub_834E0850(ctx, base);
}

REX_EXTERN(__imp__sub_834D1F70);
REX_HOOK_RAW(sub_834D1F70) {
  constexpr u32 kSetThreadName = 0x406D1388;
  if (ctx.r3.u32 == kSetThreadName && ctx.r5.u32 == 4 && ctx.r6.u32 != 0 &&
      REX_LOAD_U32(ctx.r6.u32) == 0x1000) {
    const u32 target = REX_LOAD_U32(ctx.r6.u32 + 8);
    if (target != ~u32{0}) {
      std::lock_guard guard(g_thread_lock);
      if (!g_started_threads.contains(target)) {
        return;
      }
    }
  }
  __imp__sub_834D1F70(ctx, base);
}

// Disc swap. The campaign spans two discs and goes back and forth between them: six mission maps,
// the opening one among them, and all co-op and side missions are on Disc 1, seven mission maps on
// Disc 2, and the plane between missions on both. A new game first asks for Disc 2, then for
// Disc 1 again. When a mission needs the other disc, sub_8287ECE0 creates an event, calls the
// game's wrapper sub_83C28B20(disc, event, strings), which calls XamSwapDisc, and then polls the
// event for as long as it takes. A console's XAM shows its "insert disc" screen and signals the
// event once that disc is in the drive. ReXGlue's XamSwapDisc is a stub that returns success and
// never signals it, so the game would wait for good.
//
// The port keeps both disc images next to each other: "<name>.iso" (Disc 1) and
// "<name> Disc 2.iso". The app starts from the one given as title.game_root (Disc 1 on the
// phone). The first request for the other disc mounts its image as a second device; each request
// then points game: and d: at the requested disc and signals the event, as XAM would with that
// disc inserted. The first disc stays mounted, so files the game still holds open on it keep
// working. A request for a disc whose image is missing is left pending, as on a console with no
// disc in the drive, and logged.
namespace {

constexpr std::string_view kOtherDevice = "\\Device\\SplinterCellOtherDisc";
constexpr std::string_view kDisc2Suffix = " Disc 2";

std::mutex g_disc_mutex;
u32 g_root_disc = 0;     // the disc given as title.game_root; 0 until the first request
u32 g_current_disc = 0;  // the disc game: points at
std::string g_root_device;  // the standard game partition, read from the game: link
std::filesystem::path g_other_image;

// Reads which disc the starting image is from its file name and where the other one is.
bool FindDiscs(rex::kernel::TitleRuntime& runtime) {
  const auto link = runtime.GetFileSystem().FindLink("game:");
  if (!link) {
    REXLOG_ERROR("Disc swap: game: is not linked");
    return false;
  }
  g_root_device = *link;
  const std::filesystem::path root = runtime.GetTitlePaths().game_root.Get();
  const std::string stem = root.stem().string();
  const std::string extension = root.extension().string();
  if (stem.ends_with(kDisc2Suffix)) {
    g_root_disc = 2;
    g_other_image =
        root.parent_path() / (stem.substr(0, stem.size() - kDisc2Suffix.size()) + extension);
  } else {
    g_root_disc = 1;
    g_other_image = root.parent_path() / (stem + std::string(kDisc2Suffix) + extension);
  }
  g_current_disc = g_root_disc;
  REXLOG_INFO("Disc swap: started from Disc {}; Disc {} is '{}'", g_root_disc, 3 - g_root_disc,
              g_other_image.string());
  return true;
}

// Points game: and d: at the device holding the requested disc. Returns false when that disc's
// image is not available.
bool InsertDisc(u32 disc) {
  rex::kernel::TitleRuntime* runtime = REX_RUNTIME();
  if (!runtime || (disc != 1 && disc != 2)) {
    return false;
  }
  rex::filesystem::IFileSystem& files = runtime->GetFileSystem();
  std::lock_guard lock(g_disc_mutex);
  if (!g_root_disc && !FindDiscs(*runtime)) {
    return false;
  }
  if (disc == g_current_disc) {
    return true;
  }
  std::string device = g_root_device;
  if (disc != g_root_disc) {
    const bool mounted = std::ranges::any_of(
        files.GetMounts(), [](const auto& mount) { return mount.path == kOtherDevice; });
    if (!mounted) {
      std::error_code ec;
      if (!std::filesystem::is_regular_file(g_other_image, ec)) {
        REXLOG_ERROR("Disc swap: Disc {} is not available; copy it to '{}'", disc,
                     g_other_image.string());
        return false;
      }
      if (auto result = files.Mount({std::string(kOtherDevice),
                                     rex::filesystem::ProviderType::kDiscImage,
                                     g_other_image,
                                     rex::filesystem::MountFlags::kNone,
                                     {}});
          !result) {
        REXLOG_ERROR("Disc swap: cannot mount '{}': {}", g_other_image.string(),
                     result.error().message);
        return false;
      }
      REXLOG_INFO("Disc swap: mounted '{}'", g_other_image.string());
    }
    device = std::string(kOtherDevice);
  }
  for (const char* link : {"game:", "d:"}) {
    (void)files.Unlink(link);
    if (auto result = files.Link(link, device); !result) {
      REXLOG_ERROR("Disc swap: cannot link {} to {}: {}", link, device, result.error().message);
      return false;
    }
  }
  REXLOG_INFO("Disc swap: Disc {} is now in the drive ({})", disc, device);
  g_current_disc = disc;
  return true;
}

}  // namespace

REX_EXTERN(__imp__NtSetEvent);
REX_EXTERN(__imp__sub_83C28B20);
REX_HOOK_RAW(sub_83C28B20) {
  const u32 disc = ctx.r3.u32 & 0xFF;
  const u32 event = ctx.r4.u32;
  __imp__sub_83C28B20(ctx, base);
  const u32 result = ctx.r3.u32;
  const bool inserted = result == 0 && InsertDisc(disc);
  REXLOG_INFO("XamSwapDisc({}) returned {}; {}", disc, result,
              inserted ? "signalled" : "left pending");
  if (inserted && event != 0) {
    const PPCContext saved = ctx;
    ctx.r3.u64 = event;
    ctx.r4.u64 = 0;  // no previous-state output
    __imp__NtSetEvent(ctx, base);
    ctx = saved;
  }
}

void scblacklist::ResetGameFixes() {
  {
    std::lock_guard lock(g_disc_mutex);
    g_root_disc = 0;
    g_current_disc = 0;
  }
  std::lock_guard guard(g_thread_lock);
  g_started_threads.clear();
}
