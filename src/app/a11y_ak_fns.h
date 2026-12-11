/*
 * The AccessKit functions the app uses, as an X-macro list: HEM_AK_FN(return type, name,
 * (parameters)). The library is loaded at run time (a11y_ak.c), so a missing or broken
 * library leaves the app running without screen-reader support instead of not starting.
 * No include guard: included once per use with HEM_AK_FN defined.
 */

/* the tree */
HEM_AK_FN(struct accesskit_node *, accesskit_node_new, (accesskit_role role))
HEM_AK_FN(void, accesskit_node_set_label, (struct accesskit_node * node, const char *value))
HEM_AK_FN(void, accesskit_node_set_value, (struct accesskit_node * node, const char *value))
HEM_AK_FN(void, accesskit_node_set_description,
          (struct accesskit_node * node, const char *value))
HEM_AK_FN(void, accesskit_node_set_bounds,
          (struct accesskit_node * node, struct accesskit_rect value))
HEM_AK_FN(void, accesskit_node_add_action,
          (struct accesskit_node * node, accesskit_action action))
HEM_AK_FN(void, accesskit_node_set_toggled,
          (struct accesskit_node * node, accesskit_toggled value))
HEM_AK_FN(void, accesskit_node_set_expanded, (struct accesskit_node * node, bool value))
HEM_AK_FN(void, accesskit_node_set_selected, (struct accesskit_node * node, bool value))
HEM_AK_FN(void, accesskit_node_set_disabled, (struct accesskit_node * node))
HEM_AK_FN(void, accesskit_node_set_modal, (struct accesskit_node * node))
HEM_AK_FN(void, accesskit_node_set_live, (struct accesskit_node * node, accesskit_live value))
HEM_AK_FN(void, accesskit_node_set_numeric_value, (struct accesskit_node * node, double value))
HEM_AK_FN(void, accesskit_node_set_min_numeric_value,
          (struct accesskit_node * node, double value))
HEM_AK_FN(void, accesskit_node_set_max_numeric_value,
          (struct accesskit_node * node, double value))
HEM_AK_FN(void, accesskit_node_set_numeric_value_step,
          (struct accesskit_node * node, double value))
HEM_AK_FN(void, accesskit_node_push_child, (struct accesskit_node * node, accesskit_node_id item))
HEM_AK_FN(void, accesskit_node_set_character_lengths,
          (struct accesskit_node * node, size_t length, const uint8_t *values))
HEM_AK_FN(void, accesskit_node_set_text_selection,
          (struct accesskit_node * node, struct accesskit_text_selection value))
HEM_AK_FN(struct accesskit_tree_update *, accesskit_tree_update_with_capacity_and_focus,
          (size_t capacity, accesskit_node_id focus))
HEM_AK_FN(void, accesskit_tree_update_push_node,
          (struct accesskit_tree_update * update, accesskit_node_id id,
           struct accesskit_node *node))
HEM_AK_FN(struct accesskit_tree_info *, accesskit_tree_info_new, (accesskit_node_id root))
HEM_AK_FN(void, accesskit_tree_info_set_toolkit_name,
          (struct accesskit_tree_info * tree, const char *toolkit_name))
HEM_AK_FN(void, accesskit_tree_update_set_tree_info,
          (struct accesskit_tree_update * update, struct accesskit_tree_info *tree))
HEM_AK_FN(char *, accesskit_tree_update_debug, (const struct accesskit_tree_update *tree_update))
HEM_AK_FN(void, accesskit_tree_update_free, (struct accesskit_tree_update * update))
HEM_AK_FN(void, accesskit_string_free, (char *string))
HEM_AK_FN(void, accesskit_action_request_free, (struct accesskit_action_request * request))

/* the platform adapters */
#if defined(ACCESSKIT_MACOS)
HEM_AK_FN(void, accesskit_macos_add_focus_forwarder_to_window_class, (const char *class_name))
HEM_AK_FN(struct accesskit_macos_subclassing_adapter *,
          accesskit_macos_subclassing_adapter_for_window,
          (void *window, accesskit_activation_handler_callback activation_handler,
           void *activation_handler_userdata, accesskit_action_handler_callback action_handler,
           void *action_handler_userdata))
HEM_AK_FN(void, accesskit_macos_subclassing_adapter_free,
          (struct accesskit_macos_subclassing_adapter * adapter))
HEM_AK_FN(struct accesskit_macos_queued_events *,
          accesskit_macos_subclassing_adapter_update_if_active,
          (struct accesskit_macos_subclassing_adapter * adapter,
           accesskit_tree_update_factory update_factory, void *update_factory_userdata))
HEM_AK_FN(struct accesskit_macos_queued_events *,
          accesskit_macos_subclassing_adapter_update_view_focus_state,
          (struct accesskit_macos_subclassing_adapter * adapter, bool is_focused))
HEM_AK_FN(void, accesskit_macos_queued_events_raise,
          (struct accesskit_macos_queued_events * events))
#endif
#if defined(_WIN32)
HEM_AK_FN(struct accesskit_windows_subclassing_adapter *,
          accesskit_windows_subclassing_adapter_new,
          (HWND hwnd, accesskit_activation_handler_callback activation_handler,
           void *activation_handler_userdata, accesskit_action_handler_callback action_handler,
           void *action_handler_userdata))
HEM_AK_FN(void, accesskit_windows_subclassing_adapter_free,
          (struct accesskit_windows_subclassing_adapter * adapter))
HEM_AK_FN(struct accesskit_windows_queued_events *,
          accesskit_windows_subclassing_adapter_update_if_active,
          (struct accesskit_windows_subclassing_adapter * adapter,
           accesskit_tree_update_factory update_factory, void *update_factory_userdata))
HEM_AK_FN(void, accesskit_windows_queued_events_raise,
          (struct accesskit_windows_queued_events * events))
#endif
#if defined(__linux__)
HEM_AK_FN(struct accesskit_unix_adapter *, accesskit_unix_adapter_new,
          (accesskit_activation_handler_callback activation_handler,
           void *activation_handler_userdata, accesskit_action_handler_callback action_handler,
           void *action_handler_userdata,
           accesskit_deactivation_handler_callback deactivation_handler,
           void *deactivation_handler_userdata))
HEM_AK_FN(void, accesskit_unix_adapter_free, (struct accesskit_unix_adapter * adapter))
HEM_AK_FN(void, accesskit_unix_adapter_set_root_window_bounds,
          (struct accesskit_unix_adapter * adapter, struct accesskit_rect outer,
           struct accesskit_rect inner))
HEM_AK_FN(void, accesskit_unix_adapter_update_if_active,
          (struct accesskit_unix_adapter * adapter, accesskit_tree_update_factory update_factory,
           void *update_factory_userdata))
HEM_AK_FN(void, accesskit_unix_adapter_update_window_focus_state,
          (struct accesskit_unix_adapter * adapter, bool is_focused))
#endif
