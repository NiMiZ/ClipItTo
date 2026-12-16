-- Copying a text again writes the same content, and this trigger then took the whole text out of the search index and
-- put it back. Only a real change touches the index now.
DROP TRIGGER clips_au;
CREATE TRIGGER clips_au AFTER UPDATE OF content, tag_or_note, group_name ON clips
WHEN new.content IS NOT old.content OR new.tag_or_note IS NOT old.tag_or_note OR new.group_name IS NOT old.group_name
BEGIN
    INSERT INTO clips_fts(clips_fts, rowid, tag_or_note, group_name, content)
    VALUES ('delete', old.id, old.tag_or_note, old.group_name, old.content);
    INSERT INTO clips_fts(rowid, tag_or_note, group_name, content)
    VALUES (new.id, new.tag_or_note, new.group_name, new.content);
END;

-- Newest first over the whole history: a search for a common short word stops at its first matches.
CREATE INDEX idx_clips_lastused ON clips(last_used DESC, id DESC);

-- What Recent, Favorites and the group tree ask about filed copies, without reading the copies: these columns are
-- stored after the text, so each one cost reading the whole text.
CREATE INDEX idx_clips_filed ON clips(last_used DESC, id DESC, off_recent, group_name, is_favorite, pin_position)
    WHERE is_saved = 1;
