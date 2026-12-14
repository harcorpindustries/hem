# How to drive the app through its UI tree

Kind: how-to guide. Goal: let an agent connected over MCP ([MCP 2026-07-28](../standards.md#mcp))
see the whole app interface and use its controls, as a screen reader does.

The scene tools and `app_control` cover the simulation itself. The UI tree covers everything
else on screen: every panel, menu, sheet and control, including the ones no other tool
reaches. The agent reads the app's accessibility tree with `app_ui_tree` and acts on a control
with `app_ui_act`, through the same path a screen reader uses. The
[MCP reference](../mcp.md#the-ui-tree-app-link-only) lists every argument and field.

## Before you start

- The HEM app is open, and its agent link is on: **Agent ▸ Start link**, or start the app
  with `hem --agent-port 47800`.
- Your MCP client is connected to the link with its token (**Agent ▸ Copy client config**).
  `hem-mcp` alone has no window, so it does not offer these tools.
- Screen-reader support does not need to be on. The app builds the tree whenever an agent
  reads it.

## Find a control

1. Ask for the summary of the window:

   ```text
   app_ui_tree {}
   ```

   The answer is the visible tree, a few levels deep, with the panels first. Note the
   `revision`.
2. Narrow it to the part you need. Start from a panel, and list what takes an action:

   ```text
   app_ui_tree {root: "simulation", filter: "interactive"}
   ```

   Each entry has an `id`, a `role` (`button`, `switch`, `text` and so on), a `name`, its
   `states`, its `actions` and a `path` (the panels above it).
3. If a node shows `more`, call again with `root` set to its `id` to see its children. If a
   list has `next_cursor`, call again with `cursor` set to it.

## Use the control

1. Act on it by id:

   ```text
   app_ui_act {id: "n6c1f0e9a2b7d4c31", action: "click"}
   ```

   Other actions are `focus`, `set_value` (with `value`: text, or a number in SI base units
   ([SI Brochure 9th ed.](../standards.md#si-units)) for a value field), `increment`,
   `decrement`, `expand`, `collapse` and `scroll_into_view`. The node's `actions` list says
   which it takes.
2. Read the answer: `node` is the control's state after the action. When the control went
   away (a Close button closes its sheet), `node` is `null` and `gone` is `true`.
3. See what else changed:

   ```text
   app_ui_tree {filter: "changed_since", since: 41}
   ```

   It lists only the nodes changed since that revision, and the ids removed.

## Open a sheet and close it

1. `app_ui_tree {root: "menu"}` gives the menu bar. Click **File**.
2. `app_ui_tree {filter: "interactive"}` lists the open menu. Click **Settings…**.
3. `app_ui_tree {root: "sheet", max_depth: 8}` shows the sheet: its category tabs, switches
   and Close button. While it is open, only its own controls can be used, as for a person at
   the window.
4. Click **Close**. The answer has `gone: true`.

## Follow changes without polling

Subscribe to the resource `hem://ui/tree`: with `subscriptions/listen` and
`resourceSubscriptions: ["hem://ui/tree"]` on revision 2026-07-28, or `resources/subscribe`
on earlier revisions. The app sends `notifications/resources/updated` when the tree changes,
at most four times a second. On each one, ask for `changed_since` the last revision you read.

## If an action is refused

| Message | What to do |
| --- | --- |
| no node ... in the tree now (a stale id) | The control went away or was renamed. Read the tree again. |
| ... is disabled | The message gives the reason the app shows. Fix that first. |
| ... does not take ... | Use one of the node's `actions`. |
| the dialog ... is open in front of ... | Act inside the dialog (`root: "sheet"`), or close it first. |
| the app is waiting for the user to answer a dialog | The user is answering a question about the scene. Try again shortly. |
| no control took the ... action | The control changed while the action was on its way. Read the tree again. |

## Related

- [Accessibility](../accessibility.md#the-tree-for-agents): what the tree holds and how it
  is kept private.
- [Your first agent session](../tutorials/first-agent-session.md): connect a client to HEM.
