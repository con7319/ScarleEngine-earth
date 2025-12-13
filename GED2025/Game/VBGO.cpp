#include "pch.h"
#include <Windows.h>
#include <d3dcompiler.h>
#include "DDSTextureLoader.h"
#include "VBGO.h"
#include "drawdata.h"
#include "vertex.h"
#include "camera.h"
#include "light.h"
#include "Helper.h"

#define DESTROY( x ) if( x ){ x->Release(); x = nullptr;}

using namespace DirectX;

//default vertex shader
ID3D11VertexShader* VBGO::s_pVertexShader = nullptr;
//default vertex layout
ID3D11InputLayout* VBGO::s_pVertexLayout = nullptr;
//default pixel shader
ID3D11PixelShader* VBGO::s_pPixelShader = nullptr;
//default texture (white square)
ID3D11ShaderResourceView* VBGO::s_pTextureRV = nullptr;
//default const buffer
//GPU side
ID3D11Buffer* VBGO::s_pConstantBuffer = nullptr;
//CPU side	
ConstantBuffer* VBGO::s_pCB = nullptr;
//default sampler
ID3D11SamplerState* VBGO::s_pSampler = nullptr;
// raster states
ID3D11RasterizerState* VBGO::s_pRasterStateSolid = nullptr;
ID3D11RasterizerState* VBGO::s_pRasterStateWireframe = nullptr;
bool VBGO::s_useWireframe = false;

VBGO::VBGO()
{
	//set up Buffers
	m_VertexBuffer = NULL;
	m_IndexBuffer = NULL;
	m_numPrims =0;

	m_pVertexShader = nullptr;
	m_pVertexLayout = nullptr;
	m_pPixelShader = nullptr;
	m_pTextureRV = nullptr;
	m_pConstantBuffer = nullptr;
	m_pCB = nullptr;
	m_pSampler = nullptr;
	m_pRasterState = nullptr;

	m_topology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;

	m_type = "VBGO";

	//NOTE WE DON'T CREATE ANYTHING HERE
	//WHATEVER INHERITS THIS WILL DO THAT
}

VBGO::~VBGO()
{
	//BUT WE DO TIDY THEM AWAY
	DESTROY(m_VertexBuffer);
	DESTROY(m_IndexBuffer);
	DESTROY(m_pVertexShader);
	DESTROY(m_pVertexLayout);
	DESTROY(m_pPixelShader);
	DESTROY(m_pTextureRV);
	DESTROY(m_pConstantBuffer);
	//if (m_pCB) delete m_pCB; delete this where created as there will know its type
	DESTROY(m_pSampler);
	DESTROY(m_pRasterState);
}

void VBGO::Tick(GameState* _GS)
{
	GameObject::Tick(_GS);
}

void VBGO::Draw(DrawData* _DD)
{
	//set raster state
	ID3D11RasterizerState* useRasterS = nullptr;
	if (m_pRasterState)
	{
		useRasterS = m_pRasterState;
	}
	else
	{
		useRasterS = (s_useWireframe && s_pRasterStateWireframe) ? s_pRasterStateWireframe : s_pRasterStateSolid;
		// if neither static created, leave nullptr (device will use default)
	}
	_DD->m_pd3dImmediateContext->RSSetState(useRasterS);

	// Ensure constant buffers are initialized before writing to them
	ID3D11Buffer* useCB = m_pConstantBuffer ? m_pConstantBuffer : s_pConstantBuffer;
	if (!useCB || !s_pCB)
	{
		OutputDebugStringA("VBGO::Draw - Constant buffer not initialized. Skipping draw.\n");
		return; // avoid access violation when static buffers haven't been created yet
	}

	//set standard Constant Buffer to match this object
	s_pCB->world = m_worldMat.Transpose();
	s_pCB->rot = m_rotMat.Transpose();

	//Set vertex buffer
	UINT stride = sizeof(myVertex);
	UINT offset =0;
	_DD->m_pd3dImmediateContext->IASetVertexBuffers(0,1, &m_VertexBuffer, &stride, &offset);

	// Set index buffer
	if (m_IndexBuffer)
	{
		_DD->m_pd3dImmediateContext->IASetIndexBuffer(m_IndexBuffer, m_IndexFormat,0);
	}

	//update the Constant Buffer in classes that inherit from this then push to the GPU here
	void* useCBData = m_pCB ? m_pCB : s_pCB;

	_DD->m_pd3dImmediateContext->UpdateSubresource(useCB,0, NULL, useCBData,0,0);
	_DD->m_pd3dImmediateContext->VSSetConstantBuffers(0,1, &useCB);
	_DD->m_pd3dImmediateContext->PSSetConstantBuffers(0,1, &useCB);

	//unless it has it own set them to the static defaults

	//set primitive type used
	_DD->m_pd3dImmediateContext->IASetPrimitiveTopology(m_topology);

	//set vertex layout
	//note that if you do use this you'll need to change the stride and offset above
	ID3D11InputLayout* useLayout = m_pVertexLayout ? m_pVertexLayout : s_pVertexLayout;
	_DD->m_pd3dImmediateContext->IASetInputLayout(useLayout);

	//set Vertex Shader
	ID3D11VertexShader* useVS = m_pVertexShader ? m_pVertexShader : s_pVertexShader;
	_DD->m_pd3dImmediateContext->VSSetShader(useVS, NULL,0);

	//set Pixel Shader
	ID3D11PixelShader* usePS = m_pPixelShader ? m_pPixelShader : s_pPixelShader;
	_DD->m_pd3dImmediateContext->PSSetShader(usePS, NULL,0);

	//set Texture
	ID3D11ShaderResourceView* useTex = m_pTextureRV ? m_pTextureRV : s_pTextureRV;
	_DD->m_pd3dImmediateContext->PSSetShaderResources(0,1, &useTex);

	//set sampler
	ID3D11SamplerState* useSample = m_pSampler ? m_pSampler : s_pSampler;
	_DD->m_pd3dImmediateContext->PSSetSamplers(0,1, &useSample);

	//and draw
	if (m_IndexBuffer)
	{
		_DD->m_pd3dImmediateContext->DrawIndexed(3 * m_numPrims,0,0);//number here will need to change depending on the primative topology!
	}
	else
	{
		_DD->m_pd3dImmediateContext->Draw(3 * m_numPrims,0);
	}
}

//--------------------------------------------------------------------------------------
// Compile the shader
//--------------------------------------------------------------------------------------
HRESULT VBGO::CompileShaderFromFile(LPCWSTR _szFileName, LPCSTR _szEntryPoint, LPCSTR _szShaderModel, ID3DBlob** _ppBlobOut)
{
	HRESULT hr = S_OK;

	DWORD dwShaderFlags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined( DEBUG ) || defined( _DEBUG )
	// Set the D3DCOMPILE_DEBUG flag to embed debug information in the shaders.
	// Setting this flag improves the shader debugging experience, but still allows 
	// the shaders to be optimized and to run exactly the way they will run in 
	// the release configuration of this program.
	dwShaderFlags |= D3DCOMPILE_DEBUG;
#endif

	ID3DBlob* pErrorBlob = nullptr;
	hr = D3DCompileFromFile(_szFileName, NULL, NULL, _szEntryPoint, _szShaderModel,
		dwShaderFlags,0, _ppBlobOut, &pErrorBlob);
	if (FAILED(hr))
	{
		if (pErrorBlob != NULL)
			OutputDebugStringA((char*)pErrorBlob->GetBufferPointer());
		if (pErrorBlob) pErrorBlob->Release();
		return hr;
	}
	if (pErrorBlob) pErrorBlob->Release();

	return S_OK;
}

void VBGO::Init(ID3D11Device* _GD, IEffectFactory* _EF, Game* _game)
{
}


void VBGO::VBGOInit(ID3D11Device* _GD)
{
	//set up all static stuff

	//default vertex shader
	ID3DBlob* pVertexShaderBuffer = NULL;
	// create a mutable wide string so it can bind to WCHAR* if needed
	wchar_t shaderPath[] = L"../Shaders/shader.fx";
	HRESULT hr = CompileShaderFromFile(shaderPath, "VS", "vs_4_0_level_9_1", &pVertexShaderBuffer);
	if (FAILED(hr) || pVertexShaderBuffer == nullptr) {
		OutputDebugStringA("VBGO::VBGOInit - Failed to compile vertex shader. Aborting VBGOInit.\n");
		if (pVertexShaderBuffer) pVertexShaderBuffer->Release();
		return;
	}
	hr = _GD->CreateVertexShader(pVertexShaderBuffer->GetBufferPointer(), pVertexShaderBuffer->GetBufferSize(), NULL, &s_pVertexShader);
	if (FAILED(hr)) {
		OutputDebugStringA("VBGO::VBGOInit - CreateVertexShader failed.\n");
	}

	//default pixel shader
	ID3DBlob* pPixelShaderBuffer = NULL;
	hr = CompileShaderFromFile(shaderPath, "PS", "ps_4_0_level_9_1", &pPixelShaderBuffer);
	if (FAILED(hr) || pPixelShaderBuffer == nullptr) {
		OutputDebugStringA("VBGO::VBGOInit - Failed to compile pixel shader for ps_4_0_level_9_1. Continuing without default pixel shader.\n");
		// try a higher shader model as a fallback
		hresult:
		;
		hr = CompileShaderFromFile(shaderPath, "PS", "ps_4_0", &pPixelShaderBuffer);
		if (SUCCEEDED(hr) && pPixelShaderBuffer != nullptr)
		{
			hr = _GD->CreatePixelShader(pPixelShaderBuffer->GetBufferPointer(), pPixelShaderBuffer->GetBufferSize(), nullptr, &s_pPixelShader);
			if (FAILED(hr)) {
				OutputDebugStringA("VBGO::VBGOInit - CreatePixelShader (ps_4_0) failed.\n");
			}
		}
		else
		{
			OutputDebugStringA("VBGO::VBGOInit - Fallback pixel shader compilation failed. No pixel shader will be used.\n");
		}
	}
	else
	{
		hr = _GD->CreatePixelShader(pPixelShaderBuffer->GetBufferPointer(), pPixelShaderBuffer->GetBufferSize(), nullptr, &s_pPixelShader);
		if (FAILED(hr)) {
			OutputDebugStringA("VBGO::VBGOInit - CreatePixelShader failed.\n");
		}
	}

	//default vertex layout
	hr = _GD->CreateInputLayout(myVertexLayout, ARRAYSIZE(myVertexLayout), pVertexShaderBuffer->GetBufferPointer(),
		pVertexShaderBuffer->GetBufferSize(), &s_pVertexLayout);
	if (FAILED(hr)) {
		OutputDebugStringA("VBGO::VBGOInit - CreateInputLayout failed.\n");
		s_pVertexLayout = nullptr;
	}

	//default texture (white square)
	hr = CreateDDSTextureFromFile(_GD, L"../Assets/white.dds", nullptr, &s_pTextureRV);
	if (FAILED(hr)) {
		OutputDebugStringA("VBGO::VBGOInit - CreateDDSTextureFromFile failed for ../Assets/white.dds.\n");
		s_pTextureRV = nullptr;
	}

	//default const buffer
	//GPU side
	D3D11_BUFFER_DESC bd;
	ZeroMemory(&bd, sizeof(bd));
	bd.Usage = D3D11_USAGE_DEFAULT;
	bd.ByteWidth = sizeof(ConstantBuffer);
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	bd.CPUAccessFlags =0;
	hr = _GD->CreateBuffer(&bd, NULL, &s_pConstantBuffer);
	if (FAILED(hr)) {
		OutputDebugStringA("VBGO::VBGOInit - CreateBuffer for constant buffer failed.\n");
		s_pConstantBuffer = nullptr;
	}
	//CPU side
	if (!s_pCB)
	{
		s_pCB = new ConstantBuffer();
		ZeroMemory(s_pCB, sizeof(ConstantBuffer));
	}

	//default sampler
	D3D11_SAMPLER_DESC SamDesc;
	ZeroMemory(&SamDesc, sizeof(SamDesc));
	SamDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	SamDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
	SamDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
	SamDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
	SamDesc.MipLODBias =0.0f;
	SamDesc.MaxAnisotropy =1;
	SamDesc.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
	SamDesc.BorderColor[0] = SamDesc.BorderColor[1] = SamDesc.BorderColor[2] = SamDesc.BorderColor[3] =0;
	SamDesc.MinLOD =0;
	SamDesc.MaxLOD = D3D11_FLOAT32_MAX;
	hr = _GD->CreateSamplerState(&SamDesc, &s_pSampler);
	if (FAILED(hr)) {
		OutputDebugStringA("VBGO::VBGOInit - CreateSamplerState failed.\n");
		s_pSampler = nullptr;
	}

	//Setup Raster State - solid (default)
	D3D11_RASTERIZER_DESC rasterDesc;
	ZeroMemory(&rasterDesc, sizeof(rasterDesc));
	rasterDesc.AntialiasedLineEnable = false;
	rasterDesc.CullMode = D3D11_CULL_BACK;
	rasterDesc.DepthBias =0;
	rasterDesc.DepthBiasClamp =0.0f;
	rasterDesc.DepthClipEnable = true;
	rasterDesc.FillMode = D3D11_FILL_SOLID;
	rasterDesc.FrontCounterClockwise = true;
	rasterDesc.MultisampleEnable = false;
	rasterDesc.ScissorEnable = false;
	rasterDesc.SlopeScaledDepthBias =0.0f;

	// Create the rasterizer state from the description we just filled out.
	hr = _GD->CreateRasterizerState(&rasterDesc, &s_pRasterStateSolid);
	if (FAILED(hr)) {
		OutputDebugStringA("VBGO::VBGOInit - CreateRasterizerState (solid) failed.\n");
		s_pRasterStateSolid = nullptr;
	}

	// Setup Wireframe Raster State
	rasterDesc.FillMode = D3D11_FILL_WIREFRAME;
	hr = _GD->CreateRasterizerState(&rasterDesc, &s_pRasterStateWireframe);
	if (FAILED(hr)) {
		OutputDebugStringA("VBGO::VBGOInit - CreateRasterizerState (wireframe) failed.\n");
		s_pRasterStateWireframe = nullptr;
	}

	// Keep previous behaviour: default to solid
	// no global s_pRasterState variable in header; Draw uses per-object m_pRasterState or static defaults

	// Release shader blobs we no longer need
	if (pVertexShaderBuffer) { pVertexShaderBuffer->Release(); pVertexShaderBuffer = nullptr; }
	if (pPixelShaderBuffer) { pPixelShaderBuffer->Release(); pPixelShaderBuffer = nullptr; }
}

void VBGO::SetWireframe(bool enable)
{
	s_useWireframe = enable;
}

void VBGO::UpdateConstantBuffer(DrawData* _DD)
{
 if (!s_pCB || !_DD || !_DD->m_cam) {
 OutputDebugStringA("VBGO::UpdateConstantBuffer - missing s_pCB or camera\n");
 return;
 }
 s_pCB->view = _DD->m_cam->GetView().Transpose();
 s_pCB->projection = _DD->m_cam->GetProj().Transpose();
 if (_DD->m_light)
	{
		s_pCB->lightCol = _DD->m_light->GetColour();
		s_pCB->lightPos = _DD->m_light->GetPos();
		s_pCB->ambientCol = _DD->m_light->GetAmbCol();
	}
}

void VBGO::CleanUp()
{
	//clear away all the static objects
	DESTROY(s_pVertexShader);
	DESTROY(s_pVertexLayout);
	DESTROY(s_pPixelShader);
	DESTROY(s_pTextureRV);
	DESTROY(s_pConstantBuffer);
	if (s_pCB)
	{
		delete s_pCB;
		s_pCB = nullptr;
	}
	DESTROY(s_pSampler);
	DESTROY(s_pRasterStateSolid);
	DESTROY(s_pRasterStateWireframe);
}

void VBGO::BuildIB(ID3D11Device* _GD, void* _indices, bool use32)
{
	// Validate inputs
	if (m_numPrims ==0 || _indices == nullptr)
	{
		// Nothing to create
		m_IndexBuffer = nullptr;
		return;
	}

	//structures from creating buffers
	D3D11_BUFFER_DESC bd;
	D3D11_SUBRESOURCE_DATA InitData;
	HRESULT hr = S_OK;

	//build index buffer
	ZeroMemory(&bd, sizeof(bd));
	bd.Usage = D3D11_USAGE_DEFAULT;
	// choose index size
	if (use32)
	{
		m_IndexFormat = DXGI_FORMAT_R32_UINT;
		bd.ByteWidth = sizeof(UINT) *3 * m_numPrims;
	}
	else
	{
		m_IndexFormat = DXGI_FORMAT_R16_UINT;
		bd.ByteWidth = sizeof(WORD) *3 * m_numPrims;
	}
	bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
	bd.CPUAccessFlags =0;
	ZeroMemory(&InitData, sizeof(InitData));
	InitData.pSysMem = _indices;

	hr = _GD->CreateBuffer(&bd, &InitData, &m_IndexBuffer);
	if (FAILED(hr))
	{
		OutputDebugStringA("Failed to create index buffer\n");
	}
}

void VBGO::BuildVB(ID3D11Device* _GD, int _numVerts, void* _vertices)
{
	if (_numVerts <=0 || _vertices == nullptr)
	{
		m_VertexBuffer = nullptr;
		return;
	}

	//structures from creating buffers
	D3D11_BUFFER_DESC bd;
	D3D11_SUBRESOURCE_DATA InitData;
	HRESULT hr = S_OK;

	//build vertex buffer
	ZeroMemory(&bd, sizeof(bd));
	bd.Usage = D3D11_USAGE_DEFAULT;
	bd.ByteWidth = sizeof(myVertex) * _numVerts;
	bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	bd.CPUAccessFlags =0;
	ZeroMemory(&InitData, sizeof(InitData));
	InitData.pSysMem = _vertices;
	hr = _GD->CreateBuffer(&bd, &InitData, &m_VertexBuffer);
	if (FAILED(hr))
	{
		OutputDebugStringA("Failed to create vertex buffer\n");
	}
}



void VBGO::Load(ifstream& _file)
{
	GameObject::Load(_file);
}
