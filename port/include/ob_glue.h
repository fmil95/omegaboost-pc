/* ob_glue.h: the parts of omegaboost.exe that are not the game's. */
#ifndef OB_GLUE_H
#define OB_GLUE_H

#ifdef __cplusplus
extern "C" {
#endif
/* Fills in the data that comes from the disc. Before the game runs, once the disc can be read. */
void ob_start_data(void);
#ifdef __cplusplus
}
#endif

#endif
