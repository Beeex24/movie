#pragma once

#include "destiny/model/Effect.h"

#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

namespace destiny::model {

/// Checks a descriptor before it is registered: id, name, unique parameter
/// keys, sane ranges and defaults, choices for Choice parameters...
/// Returns an error message or empty.
[[nodiscard]] std::string validateEffectInfo(const EffectInfo& info);

/// The effects available in this program. Each effect's own source file
/// registers it (render::registerBuiltinEffects() for the built-in ones;
/// later plugins), so adding an effect never changes this class or its users.
///
/// Registered descriptors are never moved or removed: pointers returned by
/// find() stay valid for the life of the program. Thread-safe (reads may
/// happen on render threads while the UI thread registers).
class EffectRegistry {
public:
    /// Adds a descriptor. Fails (returns the reason) for invalid descriptors
    /// and for a type id that is already registered.
    std::string add(EffectInfo info);

    [[nodiscard]] const EffectInfo* find(std::string_view type) const;
    /// All descriptors in registration order.
    [[nodiscard]] std::vector<const EffectInfo*> all() const;
    /// Descriptors whose name, description, type id or category contains
    /// `query` (case-insensitive for ASCII), optionally only for one target.
    /// Name matches come first. An empty query matches everything.
    [[nodiscard]] std::vector<const EffectInfo*> search(std::string_view query,
                                                        std::optional<EffectTarget> target = std::nullopt) const;
    [[nodiscard]] std::size_t size() const;

private:
    mutable std::shared_mutex m_mutex;
    std::vector<std::unique_ptr<const EffectInfo>> m_items;
};

/// The process-wide registry.
[[nodiscard]] EffectRegistry& effectRegistry();

} // namespace destiny::model
