# Gameloft GameSWF extensions (OG-131, GAMESWF.md). Included by cmake/GameSWF.cmake after the
# compatibility patches. Each patch names the original function of the retail libsanangeles.so;
# the algorithms live in port/gameswf_ext.cpp.

# character: +0x133 mouse-event member flag, +0xf8 dirty byte and +0xfc cached world matrix.
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_character.h"
    [=[	struct character : public as_object]=]
    [=[	struct character;
	// Gameloft character::get_world_matrix 0x3a9cdd (cached, see gameswf_ext.cpp).
	matrix gameloft_world_matrix(const character* ch);

	struct character : public as_object]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_character.h"
    [=[		bool		m_visible;]=]
    [=[		bool		m_visible;
		// Gameloft: +0x133 mouse-event member flag (sprite_instance::notify_set_member 0x3d40f9),
		// +0xf8 world-matrix dirty byte and +0xfc cached world matrix.
		Uint8		m_gameloft_mouse_flag = 0;
		mutable bool	m_gameloft_world_dirty = true;
		mutable matrix	m_gameloft_world_matrix;]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_character.h"
    [=[			m_matrix = m;]=]
    [=[			m_matrix = m;
			m_gameloft_world_dirty = true;]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_character.h"
    [=[void	concatenate_matrix(const matrix& m) { m_matrix.concatenate(m); }]=]
    [=[void	concatenate_matrix(const matrix& m) { m_matrix.concatenate(m); m_gameloft_world_dirty = true; }]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_character.h"
    [=[void set_parent(character* parent) { m_parent = parent; }]=]
    [=[void set_parent(character* parent) { m_parent = parent; m_gameloft_world_dirty = true; }]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_character.h"
    [=[		matrix	get_world_matrix() const
]=]
    [=[		matrix	get_world_matrix() const { return gameloft_world_matrix(this); }

		// The fork's uncached world matrix, kept for reference.
		matrix	get_world_matrix_fork() const
]=])

# sprite_instance::can_handle_mouse_event 0x3d29a5, get_topmost_mouse_entity 0x3d2b99 and the
# notify_set_member 0x3d40f9 mouse flag.
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_sprite.cpp"
    [=[	bool sprite_instance::can_handle_mouse_event()]=]
    [=[	bool gameloft_sprite_can_handle_mouse_event(sprite_instance* sprite);
	character* gameloft_sprite_topmost_mouse_entity(sprite_instance* sprite, float x, float y);
	void gameloft_notify_set_member(character* ch, const tu_stringi& name);

	bool sprite_instance::can_handle_mouse_event()]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_sprite.cpp"
    [=[		static const tu_stringi FN_NAMES[] =]=]
    [=[		return gameloft_sprite_can_handle_mouse_event(this);

		static const tu_stringi FN_NAMES[] =]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_sprite.cpp"
    [=[	// none.  Coords are in parent's frame.
	{]=]
    [=[	// none.  Coords are in parent's frame.
	{
		top_ent = gameloft_sprite_topmost_mouse_entity(this, x, y);
		return top_ent != NULL;
]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_sprite.cpp"
    [=[		return character::set_member(name, val);]=]
    [=[		gameloft_notify_set_member(this, name);
		return character::set_member(name, val);]=])

# button_character_instance::get_topmost_mouse_entity 0x3a7dd5 does not test is_enabled.
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_button.cpp"
    [=[			if (get_visible() == false || is_enabled() == false)]=]
    [=[			if (get_visible() == false)]=])

# edit_text_character::set_text_value(const tu_string&, bool) 0x3dc339, set_text(.., bool)
# 0x3dbd4d, format_text(bool) 0x3dbb9d and html_reader::parse 0x3db1ad.
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_text.h"
    [=[		void	set_text_value(const tu_string& new_text);]=]
    [=[		void	set_text_value(const tu_string& new_text);
		void	set_text_value(const tu_string& new_text, bool html);
		void	set_text(const tu_string& new_text, bool html);
		void	format_text(bool html);
		int	m_gameloft_html_override = -1;]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_text.cpp"
    [=[	void	edit_text_character::format_text()]=]
    [=[	bool gameloft_format_html_text(edit_text_character* edit, text_glyph_record& rec);

	void	edit_text_character::format_text()]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_text.cpp"
    [=[		if (m_def->m_html)]=]
    [=[		if (m_gameloft_html_override < 0 ? m_def->m_html : m_gameloft_html_override != 0)]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_text.cpp"
    [=[			is_html = format_html_text(rec);]=]
    [=[			is_html = gameloft_format_html_text(this, rec);]=])
