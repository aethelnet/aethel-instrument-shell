#include "aethel_transient_entry.h"

extern "C" {

CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_transient_init,
    aethel_transient_deinit,
    aethel_transient_get_factory
};

} // extern "C"
