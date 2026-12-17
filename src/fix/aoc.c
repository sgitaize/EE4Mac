/*
 * fix/aoc.c - lifted functions of EE-AOC.exe replaced by hand (as fix/ee.c, which
 * says why; the same functions at AoC's addresses).
 */
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"

void sub_006768FE_lifted(void);
void sub_00540306_lifted(void);
extern int ee_menu_w, ee_menu_h;

extern int ee_menu_req;                            /* dx7.c: the last mode asked for was a menu's (fonts scale) */
void ee_field_menu(int menu);                      /* dx7.c: EE_FIELD_SCALE, text fields follow the menu's form */
static void menu_size(void) {
    ee_menu_req = MEM32(esp + 4) == 1024 && MEM32(esp + 8) == 768;
    ee_field_menu(ee_menu_req);
    if (MEM32(esp + 4) == 1024 && MEM32(esp + 8) == 768 && ee_menu_w >= 1024 && ee_menu_h >= 768)
        MEM32(esp + 4) = (uint32_t)ee_menu_w, MEM32(esp + 8) = (uint32_t)ee_menu_h;
}
void sub_006768FE(void) { menu_size(); sub_006768FE_lifted(); }    /* ChangeVideoMode (0x65F314 in the base game) */
void sub_00540306(void) { menu_size(); sub_00540306_lifted(); }    /* SetVideoMode (0x53529D) */

/* Low-Level Engine's UIFontTable::GetFont(face, style, quality, size) (cdecl): CreateClosestFont's requests get
 * their own cache keys (dx7.c ee_font_request). Only passes through: the DLL's lift stays as it is. */
void sub_1027035A_lifted(void);
void ee_font_request(uint32_t sp);
void sub_1027035A(void) { ee_font_request(esp); sub_1027035A_lifted(); }
