#pragma once
void bl_tree_register(int lane);
void bl_tree_frame(unsigned frame, void (*sync_render)(void));
void bl_tree_guest_enter(void *fn);
void bl_tree_guest_leave(void *fn);
