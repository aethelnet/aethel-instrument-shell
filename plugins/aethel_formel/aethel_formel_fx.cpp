#define AETHEL_FORMEL_IS_FX 1
#include "aethel_formel_fx_entry.h"
#include "aethel_formel_plugin.hpp"

bool aethel_formel_fx_init(const char *) { return true; }
void aethel_formel_fx_deinit(void) {}
const void *aethel_formel_fx_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &aethel_formel_plug::s_fm_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &aethel_formel_plug::s_fm_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &aethel_formel_plug::s_fm_factory_as_vst3;
#endif
    return nullptr;
}
