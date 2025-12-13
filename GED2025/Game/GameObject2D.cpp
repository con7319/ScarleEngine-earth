#include "pch.h"
#include "GameObject2D.h"
#include "GameState.h"
#include "DrawData2D.h"

using namespace DirectX;

GameObject2D::GameObject2D()
{
	m_colour = Color(1.0f,1.0f,1.0f,1.0f);
	m_pos = Vector2::Zero;
	m_rotation =0.0f;
	m_scale = Vector2::One;
	m_origin = Vector2::Zero; // initialize origin to avoid garbage causing invisible drawing
}

void GameObject2D::Tick(GameState* _GD)
{
	_GD;
}