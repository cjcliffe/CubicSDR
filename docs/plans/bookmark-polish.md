# Plan: Bookmark Panel Polish

See also: [PLAN.md](../PLAN.md) | [Bookmark System](../design/bookmark-system.md) | [Visual Rendering](../design/visual-rendering.md)

Branch plan, resolved on its feature branch; not indexed.

## Current State

`BookmarkCanvas` renders a search field, a `BookmarkTree` row list, a label editor, value rows, and type-dependent action buttons. Rows come from `buildRows()` over actives, groups, recents, and ranges; search filters by AND-keywords over label, frequency, bandwidth, and type text. Gaps verified against the implementation:

- No UI path captures the active demodulator as a new bookmark (`BookmarkMgr::addBookmark` with a demodulator has no caller).
- The only context menu is "Add Group" on the Bookmarks branch row.
- Delete removes immediately, including groups with children.
- Empty tree and empty search results render as blank space.
- Rows show labels only; frequency needs a selection.
- Search shows no result count and Enter does nothing.
- The recording dot is static while the record button and spectrum labels pulse.

## Units

### 1. Add bookmark from the active demodulator (already implemented)

Dropped during implementation: selecting an Active row already bookmarks it via the GroupChoice combo (labeled "Bookmark..") or by dragging the row into a group, both routing through `addBookmark(group, demod)`. No change needed.

### 2. Per-row context menus

Right-click menu on bookmark, group, range, and recent rows offering the same actions as the props buttons for that type (activate, rename focus, move-to-group submenu or dialog, delete). Keep the existing "Add Group" menu on the Bookmarks branch.

Verify: every menu action matches its button equivalent, including disabled states where buttons disable.

### 3. Confirm non-empty group delete (already implemented)

Dropped during implementation: `removeRow` already confirms bookmark, group (with an explicit children warning), and range deletes via `openConfirm`; only ephemeral actives and recents delete instantly. No change needed.

### 4. Empty states

Dim placeholder text in the tree area: one line when the panel holds no rows at all, another when a search filters everything out. Both name the remedy ("press Add", "clear the search").

Verify: each state appears and clears at the right time, including while typing.

### 5. Frequency on rows

Bookmark and recent rows append a dim right-aligned frequency suffix to the label. Keep the tree-node single-item structure; measure the suffix so long labels truncate before it.

Verify: suffixes align across rows, survive theme changes, and never overlap the label at narrow widths.

### 6. Search result count and Enter-to-jump

Show a dim "N of M" count beside the search field while filtering, and make Enter select the first match. Escape keeps its current restore behavior.

Verify: count tracks typing and clearing, Enter selects and scrolls to the match, and Enter with no matches does nothing.

### 7. Pulsing recording dot

Drive the row recording dot's alpha with `ModeSelector::pulseBlend` off the wall clock, matching the record button and spectrum labels so all three indicators stay in sync.

Verify: the three indicators pulse together; non-recording rows are unaffected.

### 8. Reset ranges

Add a "Reset Ranges" button to the Ranges branch props plus a branch right-click menu entry. It clears custom ranges and reloads the defaults behind a confirm dialog. Strip the parenthetical frequency text from the default range labels so they no longer duplicate the row suffix column.

Verify: reset restores exactly the default set; cancel keeps customs; default rows show short labels with suffixes.

### 9. Branch context menus

Right-click menus on the Ranges branch ("Add Active Range", "Clear") and the Recent branch ("Clear"), mirroring their props buttons, with right-click select like leaf rows.

Verify: each menu action matches its button equivalent.

### 10. Bands section split

Move the built-in defaults out of Ranges into a read-only Bands branch at the bottom, backed by a static table in the manager. User ranges start empty; "Reset Ranges" becomes "Clear Ranges" (keeps its confirm). Bands render with labels and span suffixes, activate on double-click, and take no edits.

Verify: defaults appear under Bands with suffixes, fresh installs show empty Ranges, clear wipes customs only, and band expand state persists.

## Files to Modify

| File | Action |
|------|--------|
| `src/visual/BookmarkCanvas.cpp` | All seven units |
| `src/visual/BookmarkCanvas.h` | State for count display and dialog flow |
| `src/viewmodel/BookmarkTree.h` | Match-count plumbing if the canvas cannot derive it from rows |
| `tests/test_BookmarkTree.cpp` | Model-level coverage for new helpers |

## Rollback Strategy

One commit per unit in the order above; each reverts independently. Units 1–3 change behavior and need live device runs between commits; units 4–7 are presentational and verify visually.

## Verification Criteria

- New model helpers covered by `test_BookmarkTree.cpp`; full suites green on all platforms.
- Live run: add, move, rename, delete (with confirm), search, and record-dot pulse all behave as described.
- No change to the bookmark file format; existing session and bookmark files load byte-identically (save output may reorder nothing).
