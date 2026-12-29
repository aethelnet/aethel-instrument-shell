#include "aethel_karplus_entry.h"

extern "C" {

CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_karplus_init,
    aethel_karplus_deinit,
    aethel_karplus_get_factory
};

} // extern "C"
