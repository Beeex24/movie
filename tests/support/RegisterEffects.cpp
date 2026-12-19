// Linked into the test programs that use effects: the built-in effects are
// registered before any test runs (as the application does at start-up).
#include "destiny/render/EffectDefinition.h"

namespace {
const bool g_registered = [] {
    destiny::render::registerBuiltinEffects();
    return true;
}();
} // namespace
