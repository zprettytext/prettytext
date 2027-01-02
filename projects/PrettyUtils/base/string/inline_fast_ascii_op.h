#pragma once
inline int inline_fast_is_edit_control(int c)
{
	return ascci_trait_table[(unsigned char)c]&ASCII_TRAIT_EDITCONTROL;
}

