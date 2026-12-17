/*
 * fix/ee.c - lifted functions of Empire Earth.exe (2017) replaced by hand. Each
 * `void sub_XXXXXXXX(void)` here takes over from the lift (tools/apply_overrides.py
 * renames the lifted definition sub_XXXXXXXX_lifted; make runs it). Compiled like
 * generated code, with the same register globals and macros.
 */
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"

void sub_0065F314_lifted(void);
void sub_0053529D_lifted(void);
extern int ee_menu_w, ee_menu_h;                   /* main.c: the game's resolution (the display's) */

/* 0x65F314 ChangeVideoMode(w, h, force, ?) (thiscall, ret 0x10): the menus ask
 * for 1024x768 each; NeoEE's dreXmod makes that the game's resolution
 * (dreXmod.config MenuSettings, ResolutionSource Game), which it cannot do in
 * the 2017 exe lifted here. The menus' forms scale to the screen. */
extern int ee_menu_req;                            /* dx7.c: the last mode asked for was a menu's (fonts scale) */
void ee_field_menu(int menu);                      /* dx7.c: EE_FIELD_SCALE, text fields follow the menu's form */
static void menu_size(void) {
    ee_menu_req = MEM32(esp + 4) == 1024 && MEM32(esp + 8) == 768;
    ee_field_menu(ee_menu_req);
    if (MEM32(esp + 4) == 1024 && MEM32(esp + 8) == 768 && ee_menu_w >= 1024 && ee_menu_h >= 768)
        MEM32(esp + 4) = (uint32_t)ee_menu_w, MEM32(esp + 8) = (uint32_t)ee_menu_h;
}
void sub_0065F314(void) { menu_size(); sub_0065F314_lifted(); }
/* 0x53529D SetVideoMode(w, h, ...): the first menu's 1024x768 at start (0x538B41) comes straight here */
void sub_0053529D(void) { menu_size(); sub_0053529D_lifted(); }

/* 0x534433: where dreXmod's hook sits (it starts a thread that applies its patches: Camera, ...): EE_DXM_THREAD=<va> starts it here (experiment) */
void sub_00534433_lifted(void);
void ee_start_dxm_thread(void);
void ee_camera_apply(void);
void sub_00534433(void) { static int once; if (!once) once = 1, ee_start_dxm_thread(); ee_camera_apply(); sub_00534433_lifted(); }

/* 0x58E26B (camera reset; dreXmod hooks it at +6 and sets its camera: src/ee_camera.c, EE_CAMERA=0 off) */
void sub_0058E26B_lifted(void);
void ee_camera_apply(void);
void sub_0058E26B(void) { ee_camera_apply(); sub_0058E26B_lifted(); }

/* Low-Level Engine's UIFontTable::GetFont(face, style, quality, size) (cdecl): CreateClosestFont's requests get
 * their own cache keys (dx7.c ee_font_request). Only passes through: the DLL's lift stays as it is. */
void sub_1026F274_lifted(void);
void ee_font_request(uint32_t sp);
void sub_1026F274(void) { ee_font_request(esp); sub_1026F274_lifted(); }
