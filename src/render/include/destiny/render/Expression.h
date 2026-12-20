#pragma once

// エクスプレッション: a short Lua expression computes an animatable value
// from time, its keyframed value and other values (wiggle, loopOut ...).
// Sandboxed (no files, no OS), limited in time and memory, deterministic.
// docs/EXPRESSIONS.md.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace destiny::render {

struct ExpressionInput {
    double value = 0.0;      ///< the value from keyframes (or the plain value) now
    double localFrame = 0.0; ///< frames since the object's first frame
    double fps = 30.0;
    double durationFrames = 1.0;
    std::uint64_t seed = 0;  ///< stable per object and value (wiggle, random)
    /// The keyframed value of this path at another local frame (loopOut, valueAtTime).
    std::function<double(double localFrame)> valueAtFrame;
    /// First and last keyframe (local frames), when the value has keyframes.
    std::optional<std::pair<double, double>> keyRange;
    /// Another value of the same object now, by path (keyframes only, no expression).
    std::function<std::optional<double>(const std::string& path)> other;
};

struct ExpressionResult {
    double value = 0.0;
    std::string error; ///< empty on success; then `value` is the input value
};

/// Runs `code` (an expression like "wiggle(2, 30)" or statements ending in
/// "return ..."). Thread-safe (one interpreter per thread).
[[nodiscard]] ExpressionResult runExpression(const std::string& code, const ExpressionInput& input);

/// Syntax check only: empty when `code` compiles.
[[nodiscard]] std::string checkExpression(const std::string& code);

/// Seed for a value of an object (hash of the clip id and the path).
[[nodiscard]] std::uint64_t expressionSeed(std::uint64_t clipSeed, const std::string& path) noexcept;

} // namespace destiny::render
