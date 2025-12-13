#pragma once
#include "gameobject.h"
#include "ConstantBuffer.h"

//=================================================================
//the base Game Object drawn using a Vertex and Index Buffer
//all of the main aspects of drawing it have a default which is pointed to by a static pointer
//this is only used if the version for this object is not set to nullptr
//=================================================================

class VBGO :public GameObject
{
public:
	VBGO();
	virtual ~VBGO();

	virtual void Tick(GameState* _GS) override;//Update per frame
	virtual void Draw(DrawData* _DD) override;//Render the object

	virtual void Init(ID3D11Device* _GD, IEffectFactory* _EF, Game* _game) override;//Initialize any resources needed
	static void CleanUp();//clean up static resources

	//Update static const buffer required for default rendering
	static void UpdateConstantBuffer(DrawData* _DD);

	void Load(ifstream& _file) override;//Load object data from file

	//set up and then destroy all static default render stuff for VBGOs
	static void VBGOInit(ID3D11Device* _GD);

	// Toggle wireframe rendering globally
	static void SetWireframe(bool enable);

protected:

	//Direct X information for the model for this GameObject
	ID3D11Buffer* m_VertexBuffer;
	ID3D11Buffer* m_IndexBuffer;
	DXGI_FORMAT m_IndexFormat = DXGI_FORMAT_R16_UINT;
	UINT m_numPrims;

	//vertex topology in VB
	D3D_PRIMITIVE_TOPOLOGY m_topology;

	//default vertex shader
	static ID3D11VertexShader* s_pVertexShader;
	//default vertex layout
	static ID3D11InputLayout* s_pVertexLayout;
	//default pixel shader
	static ID3D11PixelShader* s_pPixelShader;
	//default texture (white square)
	static ID3D11ShaderResourceView* s_pTextureRV;
	//default const buffer
	static ID3D11Buffer* s_pConstantBuffer; 	//GPU side
	static ConstantBuffer* s_pCB; 		//CPU side
	//default sampler
	static ID3D11SamplerState* s_pSampler;
	//default raster states (solid and wireframe)
	static ID3D11RasterizerState* s_pRasterStateSolid;
	static ID3D11RasterizerState* s_pRasterStateWireframe;
	static bool s_useWireframe;

	//my vertex shader
	ID3D11VertexShader* m_pVertexShader;
	//my vertex layout
	ID3D11InputLayout* m_pVertexLayout;
	//my pixel shader
	ID3D11PixelShader* m_pPixelShader;
	//my texture
	ID3D11ShaderResourceView* m_pTextureRV;
	//my const buffer
	ID3D11Buffer* m_pConstantBuffer; //GPU side
	void* m_pCB;//CPU side
	//my sampler
	ID3D11SamplerState* m_pSampler;
	//my raster state
	ID3D11RasterizerState* m_pRasterState;

	//once populated build an Index Buffer (use32=true selects32-bit indices)
	void BuildIB(ID3D11Device* _GD, void* _indices, bool use32 = false);

	//once populated build a Vertex Buffer
	void BuildVB(ID3D11Device* _GD, int _numVerts, void* _vertices);

	// Overloads to accept either const or non-const wide strings
	static HRESULT CompileShaderFromFile(LPCWSTR _szFileName, LPCSTR _szEntryPoint, LPCSTR _szShaderModel, ID3DBlob** _ppBlobOut);


};
