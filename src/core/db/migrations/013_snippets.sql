-- Snippets: a text copy whose placeholders ({date}, {clipboard}, {ask:Name}...) are filled in when it is pasted.
-- The stored text never changes. Never set for a picture or a password copy.
ALTER TABLE clips ADD COLUMN snippet INTEGER NOT NULL DEFAULT 0 CHECK (snippet IN (0, 1));

-- The mark is part of how a copy is filed, so it travels with a sync like the note, group, star and pin do.
DROP TRIGGER clips_meta;
CREATE TRIGGER clips_meta AFTER UPDATE OF tag_or_note, group_name, is_favorite, pin_position, snippet ON clips
WHEN coalesce((SELECT value FROM meta WHERE key = 'sync_applying'), '0') <> '1'
BEGIN
    UPDATE clips SET meta_changed = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') WHERE id = new.id;
END;
