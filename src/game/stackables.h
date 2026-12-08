#ifndef ARCANUM_GAME_STACKABLES_H_
#define ARCANUM_GAME_STACKABLES_H_

#include "game/context.h"

bool stackable_is_item(int64_t item_obj);
bool stackable_is_tech_book(int64_t item_obj);
int stackable_quantity_get(int64_t item_obj);
int stackable_count(int64_t parent_obj, int64_t reference_obj);
bool stackable_same_state(int64_t first_obj, int64_t second_obj);
int64_t stackable_find_merge_target(int64_t parent_obj, int64_t reference_obj);
void stackable_copy_state(int64_t source_obj, int64_t destination_obj);
int64_t stackable_create_quantity(int64_t reference_obj, int quantity, int64_t location);
int64_t stackable_take_single(int64_t stack_obj);
bool stackable_transfer_quantity(int64_t from_obj, int64_t to_obj, int quantity, int64_t source_obj, int64_t* transferred_obj_ptr);
void stackable_consume_one(int64_t item_obj);
void stackable_hotkey_reset(void);
bool stackable_hotkey_prepare_use(int64_t item_obj);
bool stackable_hotkey_is_pending(int64_t item_obj, int location);
void stackable_hotkey_set_returned(bool returned);
void stackable_hotkey_refill_if_pending(int64_t item_obj);
bool stackable_merge_is_suppressed(void);
void stackable_merge_suppress(bool suppress);
bool stackable_merge(int64_t parent_obj, int64_t item_obj);
void stackable_collapse_inventory(int64_t parent_obj);
bool stackable_tech_book_scripts_are_suppressed(void);
void stackable_tech_book_scripts_suppress(bool suppress);
void stackable_tech_book_event(int64_t owner_obj, int attachment_point);

#endif /* ARCANUM_GAME_STACKABLES_H_ */
