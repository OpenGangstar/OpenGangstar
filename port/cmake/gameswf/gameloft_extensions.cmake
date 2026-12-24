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

# OG-177: sprite_instance::display 0x3d2f2a..0x3d2f3c selects the render handler's blend mode
# (set_blend_mode(get_blend_mode())) before the display list.
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_sprite.cpp"
    [=[	void sprite_instance::display()
	{]=]
    [=[	void gameloft_sprite_display_blend_mode(sprite_instance* sprite);

	void sprite_instance::display()
	{]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_sprite.cpp"
    [=[			advance(1);
		}

		// is the movieclip masked ?]=]
    [=[			advance(1);
		}

		gameloft_sprite_display_blend_mode(this);

		// is the movieclip masked ?]=])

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
# edit_text_character::format_text(bool) 0x3dbb9d replaces the fork layout (format_plain_text and
# its html spans) with the original append_text / align_line layout (OG-150).
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_text.cpp"
    [=[	void	edit_text_character::format_text()
	{
		if (m_font == NULL)
		{
			return;
		}

		m_text_glyph_records.resize(0);

		text_glyph_record rec;	// holds current glyph

		rec.m_style.m_scale =  m_text_height / 1024.0f;	// the EM square is 1024 x 1024
		if (m_font->is_define_font3())
		{
			// Flash 8: All the EMSquare coordinates are multiplied by 20 at export,
			// allowing fractional resolution to 1/20 of a unit.
			rec.m_style.m_scale /= 20.0f;
		}

		rec.m_style.m_leading = m_leading;
		rec.m_style.m_leading += m_font->get_leading() * rec.m_style.m_scale;

		rec.m_style.m_font = m_font.get_ptr();
		rec.m_style.m_color = m_color;

		rec.m_style.m_x_offset = fmax(0, m_left_margin + m_indent);
		rec.m_style.m_y_offset = m_text_height + (m_font->get_leading() - m_font->get_descent()) * rec.m_style.m_scale;

		rec.m_style.m_x_offset += m_def->m_rect.m_x_min;
		rec.m_style.m_y_offset += m_def->m_rect.m_y_min;

		rec.m_style.m_text_height = m_text_height;

		rec.m_style.m_has_x_offset = true;
		rec.m_style.m_has_y_offset = true;

		m_x = rec.m_style.m_x_offset;
		m_y = rec.m_style.m_y_offset;

		bool is_html = false;
		if (m_def->m_html)
		{

			// try as HTML
			is_html = format_html_text(rec);
		}

		if (is_html == false)
		{
			// use default glypth record
			format_plain_text(m_text, rec);
		}
	}]=]
    [=[	void gameloft_format_text(edit_text_character* edit, bool html);

	// Gameloft edit_text_character::format_text(bool) 0x3dbb9d: the original append_text 0x3da40d /
	// align_line 0x3d87a1 layout and html_reader::parse 0x3db1ad (gameswf_ext.cpp).
	void	edit_text_character::format_text()
	{
		gameloft_format_text(this, m_gameloft_html_override < 0 ? m_def->m_html : m_gameloft_html_override != 0);
	}]=])
# edit_text_character::display 0x3d9891 draws the records it has: the original layout does not
# depend on the world matrix, so there is no reformat when the matrix changes.
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_text.cpp"
    [=[		matrix  mat = get_world_matrix(); 
		if (mat != m_world_matrix)
		{
			m_world_matrix = mat;
			format_text();
		}
]=]
    [=[		matrix  mat = get_world_matrix(); 
		m_world_matrix = mat;
]=])
# OG-715: display 0x3d9890..0x3d9da8 draws the border (when the field has one) and then calls display_glyph_records with
# no mask between them, so a text taller or wider than its rect shows whole. format_text centres the lines of a field
# without the multiline flag on the rect, so a wrapped question starts above it; the fork's mask cut those lines off.
# Masks of the movie (clip layers, the lists) are set outside this function and still apply.
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_text.cpp"
    [=[		//  text should not exceed the bounds of the box
		render::begin_submit_mask();
		render::fill_style_color(0,	m_background_color);
		render::draw_mesh_strip(&icoords[0], 4); 
		render::end_submit_mask();

		// Draw our actual text. 
		display_glyph_records(matrix::identity, this, m_text_glyph_records, 
			m_def->m_root_def); 

		// turn off mask
		render::disable_mask();
]=]
    [=[		// Draw our actual text (the original has no mask here).
		display_glyph_records(matrix::identity, this, m_text_glyph_records, 
			m_def->m_root_def); 
]=])
