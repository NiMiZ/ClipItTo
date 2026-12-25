-- When a copy removes itself (a "forget" rule for the program it came from, app_rules). The program is not stored.
-- Never synced and never exported to a backup: elsewhere the copy would stay.
ALTER TABLE clips ADD COLUMN forget_at TEXT NULL;
CREATE INDEX idx_clips_forget ON clips(forget_at) WHERE forget_at IS NOT NULL;

-- Whatever the user does to a copy keeps it for good: pin, star, group, note, snippet mark, making it a password copy
-- (Repository::setContent does the same for an edited text). Also when a pin, star or group is taken off again later.
CREATE TRIGGER clips_keep AFTER UPDATE OF group_name, is_favorite, pin_position, secret, tag_or_note, snippet ON clips
WHEN new.forget_at IS NOT NULL
    AND (new.secret = 1 OR new.snippet = 1 OR coalesce(new.tag_or_note, '') <> '' OR new.is_favorite = 1 OR coalesce(new.group_name, '') <> '' OR new.pin_position IS NOT NULL)
BEGIN
    UPDATE clips SET forget_at = NULL WHERE id = new.id;
END;

-- As in 011, and no hash is left behind by a copy that was to be forgotten either.
DROP TRIGGER clips_tombstone;
CREATE TRIGGER clips_tombstone AFTER DELETE ON clips
WHEN old.secret = 0 AND old.paste_once = 0 AND old.forget_at IS NULL
    AND coalesce((SELECT value FROM meta WHERE key = 'sync_on'), '0') = '1'
BEGIN
    INSERT OR REPLACE INTO sync_tombstones(content_hash, deleted_at, shared)
    VALUES (old.content_hash, strftime('%Y-%m-%dT%H:%M:%fZ', 'now'),
            coalesce((SELECT value FROM meta WHERE key = 'sync_share_deletes'), '0') = '1');
END;
