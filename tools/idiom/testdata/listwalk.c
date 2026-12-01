Node *list_find(List *list, s32 id) {
    s32 i;
    Node *node;
    Node *next;
    f32 scale;
    for (i = 0; i < 2; i++) {
        for (node = list->heads[i]; node != 0; node = next) {
            next = node->next;
            if (node->id == id) {
                return node;
            }
        }
    }
    scale = 0.0f;
    list->count = 0;
    list->last = 0;
    if (list->scale > 0.0f) {
        list->scale = scale;
    }
    return 0;
}
