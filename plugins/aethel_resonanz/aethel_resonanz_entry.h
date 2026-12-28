#pragma once

#ifdef __cplusplus
extern "C" {
#endif

bool aethel_resonanz_init(const char *plugin_path);
void aethel_resonanz_deinit(void);
const void *aethel_resonanz_get_factory(const char *factory_id);

#ifdef __cplusplus
}
#endif
