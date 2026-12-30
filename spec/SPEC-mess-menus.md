# MESS menus — approved design delta

Replace the Chats/Mail category picker and persistent service chips with REC-style destinations on both clients. Use standard, emphasized symbol rows, quiet positive counts, chevrons, selection by identity and dividers between groups. No automatic reads or changes to message identity, composition or delivery.

1. All Chats includes unclassified conversations and service badges. LINE and Messages (iMessage and SMS) select their scopes explicitly. Count unread conversations with the same receipt rules as the list.
2. Promote each uniquely discovered Inbox from the committed catalog, labeled by account. Open the message list directly. Back follows the actual path. Retain exact placement links, read-only restrictions, destination-role checks and reader actions on both paths.
3. Mailboxes retains every account and folder. Use one-line rows except explicit read-only restrictions. Keep native names, role order and special icons, but remove the ordinary folder icon gutter. Show positive unread totals from complete mirrored scans, including history outside the device window, adjusted for active placement acknowledgments. Omit unknown counts. Never fetch mail in a draw pass.

Verify with isolated MESS sync tests, HELM host store, navigation, rendering and worker tests, browser fixtures, both target builds and StrictDoc. No unified mail feed or global Home changes.
