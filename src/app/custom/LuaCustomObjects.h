#pragma once

// Custom objects written in Lua (*.lua in a scripts folder). A script
// declares its values in "--@" header lines and draws in draw(c) with the
// drawing functions of `c`. See docs/CUSTOM_OBJECTS.md for the format and
// the API. Scripts run sandboxed: no files, no OS, a memory and a time limit.

#include "CustomObjects.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace destiny::ui {

/// What the header of a script declares.
struct ScriptHeader {
    model::EffectInfo info; ///< type "script.<file name without .lua>"
    bool canvasSize = true; ///< --@size canvas (default) or --@size W,H
    double width = 0.0;     ///< project pixels (when !canvasSize)
    double height = 0.0;
};

/// Reads the "--@" lines of `source`. nullopt (and `error`) when they are invalid.
[[nodiscard]] std::optional<ScriptHeader> parseScriptHeader(const std::string& source, const std::string& fileStem,
                                                            std::string* error);

struct ScriptLoadReport {
    std::vector<std::string> loaded; ///< types registered now
    std::vector<std::string> errors; ///< "file: reason"
};

/// Registers every *.lua in `folder` that is not registered yet (a type
/// stays registered for the program's life; edits to a script's drawing
/// code are picked up at the next frame, changes to its header after a restart).
ScriptLoadReport loadCustomObjectScripts(const std::filesystem::path& folder);

/// The folders scripts are loaded from: next to the program ("scripts") and
/// the user's own (created when missing). DESTINY_SCRIPT_DIR adds one more.
[[nodiscard]] std::vector<std::filesystem::path> customObjectScriptFolders();
[[nodiscard]] std::filesystem::path userScriptFolder();

/// Runs a script's draw(c) (used by the registered generators; tests).
/// Throws std::runtime_error with Lua's message on errors.
[[nodiscard]] RgbaImage runCustomObjectScript(const std::filesystem::path& file, const ScriptHeader& header,
                                              const GeneratorInput& in);

/// Limits of one draw(c) call.
inline constexpr std::size_t kScriptMemoryLimit = 256u * 1024u * 1024u;
inline constexpr long long kScriptInstructionLimit = 200'000'000;

} // namespace destiny::ui
