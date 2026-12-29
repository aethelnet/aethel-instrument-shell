#pragma once
#include <clap/clap.h>

#ifdef __cplusplus
extern "C" {
#endif

bool aethel_ode_comp_init(const char *plugin_path);
void aethel_ode_comp_deinit(void);
const void *aethel_ode_comp_get_factory(const char *factory_id);

#ifdef __cplusplus
}
#endif
