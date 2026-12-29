#include "aethel_ode_comp_entry.h"

extern "C" {

CLAP_EXPORT const struct clap_plugin_entry clap_entry = {
    CLAP_VERSION_INIT,
    aethel_ode_comp_init,
    aethel_ode_comp_deinit,
    aethel_ode_comp_get_factory
};

} // extern "C"
