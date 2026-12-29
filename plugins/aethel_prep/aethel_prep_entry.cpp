#include "aethel_prep_entry.h"

extern "C" {

CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_prep_init,
    aethel_prep_deinit,
    aethel_prep_get_factory
};

} // extern "C"
