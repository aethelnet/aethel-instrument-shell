#include "aethel_formel_fx_entry.h"

extern "C" {

CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_formel_fx_init,
    aethel_formel_fx_deinit,
    aethel_formel_fx_get_factory
};

} // extern "C"
