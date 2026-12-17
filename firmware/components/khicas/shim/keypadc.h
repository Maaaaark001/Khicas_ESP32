#ifndef CE_SHIM_KEYPADC_H
#define CE_SHIM_KEYPADC_H
/* keypadc.h shim.
 *
 * giac's kglobal.cc includes <keypadc.h> unconditionally (line 94) but every
 * use of it is commented out. The real header reaches into CE hardware ports,
 * so provide the interface and nothing else.
 *
 * kb_Data is NOT declared here: k_csdk.h owns it on this port (it is an ordinary
 * array there, see patches/_p14.py), and declaring it in both places is a
 * conflicting-declaration error.
 */
#include <stdint.h>

typedef uint8_t kb_key_t;
typedef uint16_t kb_lkey_t;

#endif
