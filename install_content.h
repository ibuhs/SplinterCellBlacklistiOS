// Disc 2 also holds the HD Texture Pack (3.0 GB), a content package that a console copies to its
// hard disk when the player asks for it. It is optional: without it the game uses the textures on
// the discs.
//
// The package is used where it is, in the app's own folder, and not unpacked. "Installing" it only
// writes its header and a note of where it is, which takes milliseconds, so it is done again at
// every start. That also keeps the note right when iOS moves the app's folder with a new build.

#pragma once

#include <chrono>
#include <filesystem>
#include <system_error>

#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/xam/content_manager.h>

namespace scblacklist {

inline constexpr const char* kHdTexturePack = "EE6AD050002B5EEB981B7E5A0F7F7B6F90F85B8855";

// Registers the package when it is in the app root. Runs before the guest starts.
inline void InstallDiscContent(rex::kernel::TitleRuntime& title,
                               const std::filesystem::path& app_root) {
  const auto start = std::chrono::steady_clock::now();
  const std::filesystem::path source = app_root / kHdTexturePack;
  std::error_code ec;
  if (!std::filesystem::is_regular_file(source, ec)) {
    REXLOG_INFO("HD Texture Pack: not present");
    return;
  }
  rex::xam::InstallOptions options;
  options.require_running_title = false;
  options.extract = false;
  if (auto result = title.GetContentManager().InstallContent(source, options); !result) {
    REXLOG_ERROR("HD Texture Pack: {}", result.error().GetDescription());
    return;
  }
  REXLOG_INFO("HD Texture Pack: ready in {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now() - start)
                  .count());
}

}  // namespace scblacklist
