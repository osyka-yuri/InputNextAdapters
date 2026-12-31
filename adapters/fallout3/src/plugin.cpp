#include "fose_sdk.hpp"
#include "native_state.hpp"

namespace {
constexpr const char* plugin_name = "InputNextFallout3";
constexpr UInt32 plugin_version = 1;
} // namespace

extern "C" bool __cdecl FOSEPlugin_Query(const FOSEInterface* fose, PluginInfo* info) {
    if (info == nullptr) {
        return false;
    }
    info->infoVersion = PluginInfo::kInfoVersion;
    info->name = plugin_name;
    info->version = plugin_version;
    return fallout3_adapter::native::supported_interface(fose);
}

extern "C" bool __cdecl FOSEPlugin_Load(const FOSEInterface* fose) {
    return fallout3_adapter::native::supported_interface(fose) &&
           fallout3_adapter::NativeState::instance().load(*fose);
}
