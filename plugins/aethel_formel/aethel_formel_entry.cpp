#include "aethel_formel_entry.h"

extern "C" {

CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_formel_init,
    aethel_formel_deinit,
    aethel_formel_get_factory
};

} // extern "C"
