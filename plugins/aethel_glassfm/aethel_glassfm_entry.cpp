#include "aethel_glassfm_entry.h"

extern "C" {

CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_glassfm_init,
    aethel_glassfm_deinit,
    aethel_glassfm_get_factory
};

} // extern "C"
