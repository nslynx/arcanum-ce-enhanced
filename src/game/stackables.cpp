#include "game/stackables.h"

#include <cstring>

#include "game/item.h"
#include "game/mp_utils.h"
#include "game/object.h"
#include "game/player.h"
#include "game/proto.h"
#include "game/script.h"
#include "ui/hotkey_ui.h"

static constexpr unsigned int kQuestItemFlagsMask = OIF_WONT_SELL | OIF_NO_DROP;
static constexpr unsigned int kTransientItemFlags = OIF_MP_INSERTED | OIF_NO_DISPLAY;
static constexpr unsigned int kIgnoredItemFlags = kTransientItemFlags | OIF_IDENTIFIED;
static constexpr unsigned int kGenericDurableFlag = 0x20;
static constexpr int kNormalInventoryLocationLimit = 1000;
static constexpr int kScriptAttachmentCount = SAP_CRITICAL_MISS + 1;
static constexpr int kTechBookFirstPrototype = 15188;
static constexpr int kTechBookLastPrototype = 15195;

static constexpr int kCommonStateFields[] = {
    OBJ_F_ITEM_WEIGHT,
    OBJ_F_ITEM_MAGIC_WEIGHT_ADJ,
    OBJ_F_ITEM_WORTH,
    OBJ_F_ITEM_MANA_STORE,
    OBJ_F_ITEM_INV_AID,
    OBJ_F_ITEM_USE_AID_FRAGMENT,
    OBJ_F_ITEM_MAGIC_TECH_COMPLEXITY,
    OBJ_F_ITEM_DISCIPLINE,
    OBJ_F_ITEM_DESCRIPTION_UNKNOWN,
    OBJ_F_ITEM_DESCRIPTION_EFFECTS,
    OBJ_F_ITEM_SPELL_1,
    OBJ_F_ITEM_SPELL_2,
    OBJ_F_ITEM_SPELL_3,
    OBJ_F_ITEM_SPELL_4,
    OBJ_F_ITEM_SPELL_5,
    OBJ_F_ITEM_SPELL_MANA_STORE,
    OBJ_F_ITEM_AI_ACTION,
};

static constexpr int kQuestPrototypeIds[] = {
    15097,
    15105,
    15159,
    15180,
    15181,
    15182,
    15183,
    15185,
    15199,
    15210,
    15211,
};

static int tech_book_script_suppression;
static int merge_suppression;
static int64_t pending_hotkey_item;
static int pending_hotkey_location = -1;
static tig_timestamp_t pending_hotkey_tick;
static bool pending_hotkey_returned;

static bool stackable_is_quest_item(int64_t item_obj)
{
    if (item_obj == OBJ_HANDLE_NULL) {
        return false;
    }

    if ((obj_field_int32_get(item_obj, OBJ_F_ITEM_FLAGS) & kQuestItemFlagsMask) != 0) {
        return true;
    }

    int prototype = sub_49B290(item_obj);
    for (int quest_prototype : kQuestPrototypeIds) {
        if (prototype == quest_prototype) {
            return true;
        }
    }

    return false;
}

bool stackable_is_item(int64_t item_obj)
{
    if (item_obj == OBJ_HANDLE_NULL || stackable_is_quest_item(item_obj)) {
        return false;
    }

    int type = obj_field_int32_get(item_obj, OBJ_F_TYPE);
    if (type == OBJ_TYPE_GENERIC
        && (obj_field_int32_get(item_obj, OBJ_F_GENERIC_FLAGS) & kGenericDurableFlag) != 0) {
        return false;
    }

    return type == OBJ_TYPE_FOOD || type == OBJ_TYPE_SCROLL || type == OBJ_TYPE_GENERIC;
}

bool stackable_is_tech_book(int64_t item_obj)
{
    int prototype = item_obj != OBJ_HANDLE_NULL ? sub_49B290(item_obj) : 0;
    return prototype >= kTechBookFirstPrototype && prototype <= kTechBookLastPrototype;
}

int stackable_quantity_get(int64_t item_obj)
{
    if (item_obj == OBJ_HANDLE_NULL) {
        return 1;
    }

    int quantity = obj_field_int32_get(item_obj, OBJ_F_ITEM_PAD_I_1);
    return quantity > 1 ? quantity : 1;
}

static bool stackable_same_script_state(int64_t first_obj, int64_t second_obj)
{
    for (int index = 0; index < kScriptAttachmentCount; index++) {
        Script first{};
        Script second{};
        obj_arrayfield_script_get(first_obj, OBJ_F_SCRIPTS_IDX, index, &first);
        obj_arrayfield_script_get(second_obj, OBJ_F_SCRIPTS_IDX, index, &second);
        if (std::memcmp(&first, &second, sizeof(first)) != 0) {
            return false;
        }
    }

    return true;
}

bool stackable_same_state(int64_t first_obj, int64_t second_obj)
{
    if (!stackable_is_item(first_obj) || !stackable_is_item(second_obj)
        || sub_49B290(first_obj) != sub_49B290(second_obj)) {
        return false;
    }

    int type = obj_field_int32_get(first_obj, OBJ_F_TYPE);
    if (type != obj_field_int32_get(second_obj, OBJ_F_TYPE)) {
        return false;
    }

    unsigned int first_flags = obj_field_int32_get(first_obj, OBJ_F_ITEM_FLAGS) & ~kIgnoredItemFlags;
    unsigned int second_flags = obj_field_int32_get(second_obj, OBJ_F_ITEM_FLAGS) & ~kIgnoredItemFlags;
    if (first_flags != second_flags) {
        return false;
    }

    for (int field : kCommonStateFields) {
        if (obj_field_int32_get(first_obj, field) != obj_field_int32_get(second_obj, field)) {
            return false;
        }
    }

    int type_fields[3]{};
    int type_field_count = 0;
    switch (type) {
    case OBJ_TYPE_FOOD:
        type_fields[type_field_count++] = OBJ_F_FOOD_FLAGS;
        break;
    case OBJ_TYPE_SCROLL:
        type_fields[type_field_count++] = OBJ_F_SCROLL_FLAGS;
        break;
    case OBJ_TYPE_GENERIC:
        type_fields[type_field_count++] = OBJ_F_GENERIC_FLAGS;
        type_fields[type_field_count++] = OBJ_F_GENERIC_USAGE_BONUS;
        type_fields[type_field_count++] = OBJ_F_GENERIC_USAGE_COUNT_REMAINING;
        break;
    default:
        return false;
    }

    for (int index = 0; index < type_field_count; index++) {
        int field = type_fields[index];
        if (obj_field_int32_get(first_obj, field) != obj_field_int32_get(second_obj, field)) {
            return false;
        }
    }

    return stackable_same_script_state(first_obj, second_obj);
}

void stackable_copy_state(int64_t source_obj, int64_t destination_obj)
{
    int flags = obj_field_int32_get(source_obj, OBJ_F_ITEM_FLAGS) & ~kTransientItemFlags;
    obj_field_int32_set(destination_obj, OBJ_F_ITEM_FLAGS, flags);

    for (int field : kCommonStateFields) {
        obj_field_int32_set(destination_obj, field, obj_field_int32_get(source_obj, field));
    }

    int type = obj_field_int32_get(source_obj, OBJ_F_TYPE);
    switch (type) {
    case OBJ_TYPE_FOOD:
        obj_field_int32_set(destination_obj, OBJ_F_FOOD_FLAGS, obj_field_int32_get(source_obj, OBJ_F_FOOD_FLAGS));
        break;
    case OBJ_TYPE_SCROLL:
        obj_field_int32_set(destination_obj, OBJ_F_SCROLL_FLAGS, obj_field_int32_get(source_obj, OBJ_F_SCROLL_FLAGS));
        break;
    case OBJ_TYPE_GENERIC:
        obj_field_int32_set(destination_obj, OBJ_F_GENERIC_FLAGS, obj_field_int32_get(source_obj, OBJ_F_GENERIC_FLAGS));
        obj_field_int32_set(destination_obj, OBJ_F_GENERIC_USAGE_BONUS, obj_field_int32_get(source_obj, OBJ_F_GENERIC_USAGE_BONUS));
        obj_field_int32_set(destination_obj, OBJ_F_GENERIC_USAGE_COUNT_REMAINING, obj_field_int32_get(source_obj, OBJ_F_GENERIC_USAGE_COUNT_REMAINING));
        break;
    default:
        break;
    }

    Script zero_script{};
    for (int index = 0; index < kScriptAttachmentCount; index++) {
        Script source_script{};
        Script destination_script{};
        obj_arrayfield_script_get(source_obj, OBJ_F_SCRIPTS_IDX, index, &source_script);
        obj_arrayfield_script_get(destination_obj, OBJ_F_SCRIPTS_IDX, index, &destination_script);
        if (std::memcmp(&source_script, &zero_script, sizeof(source_script)) != 0
            || std::memcmp(&destination_script, &zero_script, sizeof(destination_script)) != 0) {
            obj_arrayfield_script_set(destination_obj, OBJ_F_SCRIPTS_IDX, index, &source_script);
        }
    }
}

int stackable_count(int64_t parent_obj, int64_t reference_obj)
{
    int total = stackable_quantity_get(reference_obj);
    int inventory_num_field;
    int inventory_list_field;

    if (!inventory_fields_from_obj_type(obj_field_int32_get(parent_obj, OBJ_F_TYPE),
            &inventory_num_field,
            &inventory_list_field)) {
        return total;
    }

    int count = obj_field_int32_get(parent_obj, inventory_num_field);
    for (int index = 0; index < count; index++) {
        int64_t item_obj = obj_arrayfield_handle_get(parent_obj, inventory_list_field, index);
        if (item_obj != reference_obj && stackable_same_state(reference_obj, item_obj)) {
            total += stackable_quantity_get(item_obj);
        }
    }

    return total;
}

int64_t stackable_find_merge_target(int64_t parent_obj, int64_t reference_obj)
{
    int inventory_num_field;
    int inventory_list_field;

    if (parent_obj == OBJ_HANDLE_NULL
        || !inventory_fields_from_obj_type(obj_field_int32_get(parent_obj, OBJ_F_TYPE),
            &inventory_num_field,
            &inventory_list_field)) {
        return OBJ_HANDLE_NULL;
    }

    int count = obj_field_int32_get(parent_obj, inventory_num_field);
    for (int index = 0; index < count; index++) {
        int64_t item_obj = obj_arrayfield_handle_get(parent_obj, inventory_list_field, index);
        if (item_obj == reference_obj || !stackable_same_state(reference_obj, item_obj)) {
            continue;
        }

        int location = item_inventory_location_get(item_obj);
        if (!IS_HOTKEY_INV_LOC(location)) {
            return item_obj;
        }
    }

    return OBJ_HANDLE_NULL;
}

bool stackable_tech_book_scripts_are_suppressed(void)
{
    return tech_book_script_suppression != 0;
}

void stackable_tech_book_event(int64_t owner_obj, int attachment_point)
{
    if (owner_obj == OBJ_HANDLE_NULL || !obj_type_is_critter(obj_field_int32_get(owner_obj, OBJ_F_TYPE))) {
        return;
    }

    int count = obj_field_int32_get(owner_obj, OBJ_F_CRITTER_INVENTORY_NUM);
    for (int index = 0; index < count; index++) {
        int64_t item_obj = obj_arrayfield_handle_get(owner_obj, OBJ_F_CRITTER_INVENTORY_LIST_IDX, index);
        if (stackable_is_tech_book(item_obj)) {
            object_script_execute(owner_obj, item_obj, OBJ_HANDLE_NULL, attachment_point, 0);
        }
    }
}

bool stackable_merge_is_suppressed(void)
{
    return merge_suppression != 0;
}

void stackable_merge_suppress(bool suppress)
{
    if (suppress) {
        merge_suppression++;
    } else {
        merge_suppression--;
    }
}

void stackable_tech_book_scripts_suppress(bool suppress)
{
    if (suppress) {
        tech_book_script_suppression++;
    } else {
        tech_book_script_suppression--;
    }
}

int64_t stackable_create_quantity(int64_t reference_obj, int quantity, int64_t location)
{
    int64_t item_obj = OBJ_HANDLE_NULL;
    if (reference_obj != OBJ_HANDLE_NULL
        && mp_object_create(sub_49B290(reference_obj), location, &item_obj)) {
        stackable_copy_state(reference_obj, item_obj);
        if (quantity > 1) {
            obj_field_int32_set(item_obj, OBJ_F_ITEM_PAD_I_1, quantity);
        }
    }

    return item_obj;
}

int64_t stackable_take_single(int64_t stack_obj)
{
    if (stackable_quantity_get(stack_obj) <= 1) {
        item_flags_unset(stack_obj, kTransientItemFlags);
        obj_field_int32_set(stack_obj, OBJ_F_ITEM_PAD_I_1, 0);
        return stack_obj;
    }

    int64_t pc_obj = player_get_local_pc_obj();
    int64_t location = obj_field_int64_get(pc_obj, OBJ_F_LOCATION);
    int64_t single_obj = stackable_create_quantity(stack_obj, 1, location);
    if (single_obj == OBJ_HANDLE_NULL) {
        return OBJ_HANDLE_NULL;
    }

    object_pickup(single_obj, pc_obj);
    stackable_merge_suppress(true);
    stackable_tech_book_scripts_suppress(true);
    item_insert(single_obj, pc_obj, item_inventory_location_get(stack_obj));
    stackable_tech_book_scripts_suppress(false);
    stackable_merge_suppress(false);

    obj_field_int32_set(stack_obj, OBJ_F_ITEM_PAD_I_1, stackable_quantity_get(stack_obj) - 1);
    item_flags_unset(stack_obj, OIF_NO_DISPLAY);
    return single_obj;
}

bool stackable_transfer_quantity(int64_t from_obj, int64_t to_obj, int quantity, int64_t source_obj, int64_t* transferred_obj_ptr)
{
    if (transferred_obj_ptr != NULL) {
        *transferred_obj_ptr = OBJ_HANDLE_NULL;
    }

    if (quantity == 0 || from_obj == to_obj) {
        return true;
    }

    if (source_obj == OBJ_HANDLE_NULL || quantity < 0) {
        return false;
    }

    int remaining = from_obj != OBJ_HANDLE_NULL ? stackable_quantity_get(source_obj) : 0;
    if (from_obj != OBJ_HANDLE_NULL && remaining < quantity) {
        return false;
    }

    int64_t created_obj = OBJ_HANDLE_NULL;
    int64_t merge_target = OBJ_HANDLE_NULL;
    if (to_obj != OBJ_HANDLE_NULL) {
        created_obj = stackable_create_quantity(source_obj, quantity, obj_field_int64_get(to_obj, OBJ_F_LOCATION));
        if (created_obj == OBJ_HANDLE_NULL) {
            return false;
        }
        merge_target = stackable_find_merge_target(to_obj, created_obj);
    }

    if (from_obj != OBJ_HANDLE_NULL && remaining > quantity) {
        obj_field_int32_set(source_obj, OBJ_F_ITEM_PAD_I_1, remaining - quantity);
    }

    if (to_obj != OBJ_HANDLE_NULL && !item_transfer(created_obj, to_obj)) {
        if (from_obj != OBJ_HANDLE_NULL) {
            obj_field_int32_set(source_obj, OBJ_F_ITEM_PAD_I_1, remaining);
        }
        object_destroy(created_obj);
        return false;
    }

    if (transferred_obj_ptr != NULL) {
        *transferred_obj_ptr = merge_target != OBJ_HANDLE_NULL ? merge_target : created_obj;
    }

    if (from_obj != OBJ_HANDLE_NULL && remaining > quantity && stackable_is_tech_book(source_obj)) {
        for (int index = 0; index < quantity; index++) {
            object_script_execute_once(from_obj, source_obj, OBJ_HANDLE_NULL, SAP_REMOVE_ITEM, 0);
        }
    }

    if (from_obj != OBJ_HANDLE_NULL && remaining == quantity) {
        object_destroy(source_obj);
    }

    sub_466D60(from_obj);
    sub_466D60(to_obj);
    return true;
}

void stackable_consume_one(int64_t item_obj)
{
    int quantity = stackable_quantity_get(item_obj);
    if (!stackable_is_item(item_obj) || quantity <= 1) {
        object_destroy(item_obj);
        return;
    }

    obj_field_int32_set(item_obj, OBJ_F_ITEM_PAD_I_1, quantity - 1);

    int64_t parent_obj = OBJ_HANDLE_NULL;
    item_parent(item_obj, &parent_obj);
    if (parent_obj != OBJ_HANDLE_NULL && stackable_is_tech_book(item_obj)) {
        object_script_execute_once(parent_obj, item_obj, OBJ_HANDLE_NULL, SAP_REMOVE_ITEM, 0);
    }
    sub_466D60(parent_obj);
}

void stackable_hotkey_reset(void)
{
    pending_hotkey_item = OBJ_HANDLE_NULL;
    pending_hotkey_location = -1;
    pending_hotkey_tick = 0;
    pending_hotkey_returned = false;
    hotkey_ui_visual_reset();
}

bool stackable_hotkey_prepare_use(int64_t item_obj)
{
    int location = item_inventory_location_get(item_obj);
    if (stackable_is_item(item_obj) && stackable_quantity_get(item_obj) > 1) {
        return false;
    }
    if (!IS_HOTKEY_INV_LOC(location)) {
        return true;
    }

    tig_timestamp_t now;
    tig_timer_now(&now);
    if (pending_hotkey_item == item_obj && !pending_hotkey_returned
        && tig_timer_elapsed(pending_hotkey_tick) < 500) {
        return false;
    }

    pending_hotkey_item = item_obj;
    pending_hotkey_location = location;
    pending_hotkey_tick = now;
    pending_hotkey_returned = false;
    return true;
}

bool stackable_hotkey_is_pending(int64_t item_obj, int location)
{
    return item_obj != OBJ_HANDLE_NULL
        && pending_hotkey_item == item_obj && pending_hotkey_location == location;
}

void stackable_hotkey_set_returned(bool returned)
{
    pending_hotkey_returned = returned;
}

void stackable_hotkey_refill_if_pending(int64_t item_obj)
{
    if (!stackable_hotkey_is_pending(item_obj, pending_hotkey_location)) {
        return;
    }

    int location = pending_hotkey_location;
    stackable_hotkey_reset();
    if (!IS_HOTKEY_INV_LOC(location)) {
        return;
    }

    int index = location - 2000;
    int64_t pc_obj = player_get_local_pc_obj();
    int64_t stack_obj = stackable_find_merge_target(pc_obj, item_obj);
    int64_t single_obj = stack_obj != OBJ_HANDLE_NULL ? stackable_take_single(stack_obj) : OBJ_HANDLE_NULL;
    sub_57EF90(index);
    if (single_obj != OBJ_HANDLE_NULL) {
        item_location_set(single_obj, location);
    }
}

bool stackable_merge(int64_t parent_obj, int64_t item_obj)
{
    int64_t target_obj = stackable_find_merge_target(parent_obj, item_obj);
    if (target_obj == OBJ_HANDLE_NULL) {
        return false;
    }

    unsigned int target_flags = obj_field_int32_get(target_obj, OBJ_F_ITEM_FLAGS);
    unsigned int source_flags = obj_field_int32_get(item_obj, OBJ_F_ITEM_FLAGS);
    obj_field_int32_set(target_obj,
        OBJ_F_ITEM_FLAGS,
        target_flags | (source_flags & OIF_IDENTIFIED));

    int combined = stackable_quantity_get(target_obj) + stackable_quantity_get(item_obj);
    obj_field_int32_set(target_obj, OBJ_F_ITEM_PAD_I_1, combined);

    stackable_tech_book_scripts_suppress(true);
    object_destroy(item_obj);
    stackable_tech_book_scripts_suppress(false);

    return true;
}

void stackable_collapse_inventory(int64_t parent_obj)
{
    static int depth;
    int inventory_num_field;
    int inventory_list_field;

    if (parent_obj == OBJ_HANDLE_NULL || depth != 0
        || !inventory_fields_from_obj_type(obj_field_int32_get(parent_obj, OBJ_F_TYPE),
            &inventory_num_field,
            &inventory_list_field)) {
        return;
    }

    depth++;
    int count = obj_field_int32_get(parent_obj, inventory_num_field);
    int index = 0;
    while (index < count) {
        int64_t item_obj = obj_arrayfield_handle_get(parent_obj, inventory_list_field, index);
        int location = item_obj != OBJ_HANDLE_NULL ? item_inventory_location_get(item_obj) : -1;
        if (stackable_is_item(item_obj) && !IS_HOTKEY_INV_LOC(location)
            && stackable_merge(parent_obj, item_obj)) {
            int new_count = obj_field_int32_get(parent_obj, inventory_num_field);
            if (new_count >= count) {
                break;
            }
            count = new_count;
            continue;
        }
        index++;
    }
    depth--;
}
