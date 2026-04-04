/**
 * @file edm_panel_esp32p4.h
 */

#ifndef EDM_PANEL_ESP32P4_H
#define EDM_PANEL_ESP32P4_H

#ifdef __cplusplus
extern "C" {
#endif

/*********************
 *      INCLUDES
 *********************/

#include "edm_panel_esp32p4_gen.h"

/*********************
 *      DEFINES
 *********************/

/**********************
 *      TYPEDEFS
 **********************/

/**********************
 * GLOBAL VARIABLES
 **********************/

/**********************
 * GLOBAL PROTOTYPES
 **********************/

/**
 * Initialize the component library
 */
void edm_panel_esp32p4_init(const char * asset_path);

/**********************
 *      MACROS
 **********************/

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif /*EDM_PANEL_ESP32P4_H*/