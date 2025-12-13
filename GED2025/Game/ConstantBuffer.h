#pragma once

//=================================================================
//constant buffer for the base shader used for the VBGO renderer
//=================================================================

#include <windows.h>
#include <d3d11.h>
#include <SimpleMath.h>

using namespace DirectX;
using namespace SimpleMath;

//as passing to GPU needs to be correctly memory aligned
__declspec(align(16))
struct ConstantBuffer
{
	Matrix	world;
	Matrix	view;
	Matrix	projection;
	Matrix	rot;
	Color	lightCol;
	Color	ambientCol;
	Vector3 lightPos;
	char dummy[4];
	// application-defined
	Vector2 heightRange; // x = minHeight, y = maxHeight
	Vector2 edgeParams; // x = edge sensitivity threshold, y = unused (padding)
};