#include "pch.h"
#include "TerrainManager.h"
#include "PerlinNoise.h"
#include "Game.h"
#include "TextGO2D.h"
#include "GameState.h"
#include <cmath>
#include <cstdio>
#include <iostream>
#include <chrono>
#include <cstdlib>

using std::cout;

// C++14 compatibility: provide clamp implementation (std::clamp is C++17)
template <typename T>
static T clampT(const T& v, const T& lo, const T& hi)
{
	return (v < lo) ? lo : (v > hi ? hi : v);
}

// Simple fractal Brownian motion using Perlin noise
// Reduced default persistence to make higher-frequency octaves lower amplitude (smoother terrain)
static float FBM(float x, float z, int octaves =4, float lacunarity =2.0f, float persistence =0.35f)
{
	float amplitude =1.0f;
	float frequency =1.0f;
	float sum =0.0f;
	float ampSum =0.0f;

	for (int i =0; i < octaves; ++i)
	{
		float n = PerlinNoise::GetNoise(x * frequency, z * frequency); // assume returns roughly -1..1
		sum += n * amplitude;
		ampSum += amplitude;
		amplitude *= persistence;
		frequency *= lacunarity;
	}

	// normalize to -1..1
	if (ampSum !=0.0f)
		sum /= ampSum;
	return sum;
}

TerrainManager::TerrainManager()
{
	// Initialize the noise seed to a stable default
	PerlinNoise::SetSeed(12345);
}

TerrainManager::~TerrainManager()
{
	ClearChunks();
}

void TerrainManager::ClearChunks()
{
	for (TerrainChunk* c : m_chunks)
	{
		delete c;
	}
	m_chunks.clear();
}

void TerrainManager::BuildChunks()
{
	// Remove any existing chunks first
	ClearChunks();

	// Create a grid of chunks around the manager position
	for (int cX =0; cX < m_numChunksX; ++cX)
	{
		for (int cZ =0; cZ < m_numChunksZ; ++cZ)
		{
			// temporary CPU-side voxel data buffer
			int chunkData[CHUNK_WIDTH][CHUNK_HEIGHT][CHUNK_DEPTH];

			// world-space base for this chunk (place chunks relative to manager position)
			float chunkWorldX = m_pos.x + cX * CHUNK_WIDTH * VOXEL_SCALE;
			float chunkWorldZ = m_pos.z + cZ * CHUNK_DEPTH * VOXEL_SCALE;

			// First pass: compute per-column noise values (0..1)
			float noiseMap[CHUNK_WIDTH][CHUNK_DEPTH];
			for (int x =0; x < CHUNK_WIDTH; ++x)
			{
				for (int z =0; z < CHUNK_DEPTH; ++z)
				{
					float worldX = chunkWorldX + (x * VOXEL_SCALE);
					float worldZ = chunkWorldZ + (z * VOXEL_SCALE);

					// multi-octave noise (-1..1)
					float noiseFBM = FBM(worldX * m_noiseScale, worldZ * m_noiseScale,5,2.0f,0.35f);
					float noiseVal =0.5f * (noiseFBM +1.0f); // map to0..1
					noiseMap[x][z] = noiseVal;
				}
			}

			// Smoothing pass: simple3x3 box blur to reduce spiky columns
			float smoothMap[CHUNK_WIDTH][CHUNK_DEPTH];
			for (int x =0; x < CHUNK_WIDTH; ++x)
			{
				for (int z =0; z < CHUNK_DEPTH; ++z)
				{
					float sum =0.0f;
					int count =0;
					for (int dx = -1; dx <=1; ++dx)
					{
						int nx = x + dx;
						if (nx <0 || nx >= CHUNK_WIDTH) continue;
						for (int dz = -1; dz <=1; ++dz)
						{
							int nz = z + dz;
							if (nz <0 || nz >= CHUNK_DEPTH) continue;
							sum += noiseMap[nx][nz];
							++count;
						}
					}
					smoothMap[x][z] = (count >0) ? (sum / static_cast<float>(count)) : noiseMap[x][z];
				}
			}

			// Also compute a low-frequency bias map (broad hills) and combine it with the smoothed map
			// This makes the terrain more 'hill-like' by introducing large-scale elevation variation
			float biasMap[CHUNK_WIDTH][CHUNK_DEPTH];
			for (int x =0; x < CHUNK_WIDTH; ++x)
			{
				for (int z =0; z < CHUNK_DEPTH; ++z)
				{
					float worldX = chunkWorldX + (x * VOXEL_SCALE);
					float worldZ = chunkWorldZ + (z * VOXEL_SCALE);
					// lower frequency, slightly higher persistence for broad hills
					float biasFBM = FBM(worldX * m_noiseScale *0.2f, worldZ * m_noiseScale *0.2f,3,2.0f,0.6f);
					float biasVal =0.5f * (biasFBM +1.0f);
					biasMap[x][z] = biasVal;
				}
			}

			// Interpret m_heightMultiplier as a world-space height in the same units as VOXEL_SCALE.
			// Convert that height to a maximum voxel height within a chunk and then scale by the smoothed noise value.
			float maxHeightUnits = m_heightMultiplier;
			int maxVoxelHeight = static_cast<int>(std::floor(maxHeightUnits / VOXEL_SCALE));
			// clamp maxVoxelHeight to chunk bounds
			if (maxVoxelHeight <0)
				maxVoxelHeight =0;
			if (maxVoxelHeight > (CHUNK_HEIGHT -1))
				maxVoxelHeight = (CHUNK_HEIGHT -1);

			// fill voxel column data using smoothed heights combined with bias (broad hills)
			for (int x =0; x < CHUNK_WIDTH; ++x)
			{
				for (int z =0; z < CHUNK_DEPTH; ++z)
				{
					int terrainHeight =0;
					if (maxVoxelHeight >0)
					{
						float smoothedVal = smoothMap[x][z];
						float biasVal = biasMap[x][z];
						// weight how much the low-frequency bias influences the final height (0..1)
						float hillWeight = clampT<float>(m_hillWeight, m_hillWeightMin, m_hillWeightMax);
						float combined = smoothedVal * (1.0f - hillWeight) + biasVal * hillWeight;
						// optional: apply gentle curve to emphasize mid/low ranges and suppress extremes
						combined = std::pow(combined,0.95f);
						// Controlled depth blending: allow noise to use a fraction of the remaining chunk depth
						float depthBlend = clampT<float>(m_depthBlend, m_depthBlendMin, m_depthBlendMax);
						float extraDepth = (static_cast<float>(CHUNK_HEIGHT -1) - static_cast<float>(maxVoxelHeight)) * depthBlend;
						float effectiveMax = static_cast<float>(maxVoxelHeight) + extraDepth;
						terrainHeight = static_cast<int>(std::floor(combined * effectiveMax));
					}
					// ensure in-range
					if (terrainHeight <0)
						terrainHeight =0;
					if (terrainHeight > (CHUNK_HEIGHT -1))
						terrainHeight = CHUNK_HEIGHT -1;

					for (int y =0; y < CHUNK_HEIGHT; ++y)
					{
						chunkData[x][y][z] = (y <= terrainHeight) ?1 :0;
					}
				}
			}

			// create and initialize chunk
			TerrainChunk* newChunk = new TerrainChunk();
			newChunk->LoadData(chunkData, Vector3(chunkWorldX, m_pos.y, chunkWorldZ));
			newChunk->Init(m_device, m_fxFactory, m_game);
			m_chunks.push_back(newChunk);
		}
	}

	// Reset rebuild tracking
	m_rebuildPending = false;
	m_rebuildTimer =0.0f;
}

void TerrainManager::Init(ID3D11Device* _GD, IEffectFactory* _EF, Game* _gam)
{
	m_device = _GD;
	m_fxFactory = _EF;
	m_game = _gam;

	BuildChunks();
}

void TerrainManager::Tick(GameState* _GS)
{
	// Reset per-frame chunk change flags
	m_chunkChangedThisFrame[0] = false;
	m_chunkChangedThisFrame[1] = false;

	// Update chunks
	for (TerrainChunk* c : m_chunks)
	{
		c->Tick(_GS);
	}

	// Apply continuous accumulators
	float dt = _GS ? _GS->m_dt :0.0f;
	bool anyChanged = false;

	if (dt >0.0f)
	{
		// Ensure chunk-count accumulators/residuals are cleared because we use tap-only for chunk counts
		m_accumulators[0] =0.0f;
		m_accumulators[1] =0.0f;
		m_residuals[0] =0.0f;
		m_residuals[1] =0.0f;

		// Only process continuous parameters (noise scale and height multiplier)
		for (int i =2; i < PARAM_COUNT; ++i)
		{
			if (m_accumulators[i] ==0.0f)
				continue;
			float delta = m_accumulators[i] * dt;

			if (i ==2)
			{
				float old = m_noiseScale;
				m_noiseScale = clampT<float>(m_noiseScale + delta, m_noiseScaleMin, m_noiseScaleMax);
				if (fabsf(m_noiseScale - old) >1e-6f)
					anyChanged = true;
			}
			else if (i ==3)
			{
				float old = m_heightMultiplier;
				m_heightMultiplier = clampT<float>(m_heightMultiplier + delta, m_heightMultiplierMin, m_heightMultiplierMax);
				if (fabsf(m_heightMultiplier - old) >1e-6f)
					anyChanged = true;
			}
			else if (i ==5)
			{
				float old = m_hillWeight;
				m_hillWeight = clampT<float>(m_hillWeight + delta, m_hillWeightMin, m_hillWeightMax);
				if (fabsf(m_hillWeight - old) >1e-6f)
					anyChanged = true;
			}
			else if (i ==6)
			{
				float old = m_depthBlend;
				m_depthBlend = clampT<float>(m_depthBlend + delta, m_depthBlendMin, m_depthBlendMax);
				if (fabsf(m_depthBlend - old) >1e-6f)
					anyChanged = true;
			}
		}
	}

	if (anyChanged)
	{
		// debounce rebuilds: schedule immediate rebuild (keeping behaviour similar to original)
		m_rebuildPending = true;
		m_rebuildTimer =0.0f;
	}

	if (m_rebuildPending)
	{
		m_rebuildTimer += dt;
		if (m_rebuildTimer >= m_rebuildCooldown)
		{
			BuildChunks();
			try
			{
				GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
				TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
				std::string s = GetStatusString();
				// cout << "TerrainManager: SetText with '" << s << "'\n";
				if (txt) txt->SetText(s);
			}
			catch (...) {}
		}
	}
}

void TerrainManager::Draw(DrawData* _DD)
{
	for (TerrainChunk* c : m_chunks)
	{
		c->Draw(_DD);
	}
}

// Public input API
void TerrainManager::SelectNextParameter()
{
	// wrap selection across7 parameters (ChunksX, ChunksZ, Noise, Height, HillWeight, DepthBlend, Seed)
	m_selectedIndex = (m_selectedIndex +1) %7;
	try
	{
		GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
		TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
		std::string s = GetStatusString();
		//cout << "TerrainManager: SetText with '" << s << "'\n";
		if (txt) txt->SetText(s);
	}
	catch (...) {}
}

void TerrainManager::SelectPrevParameter()
{
	m_selectedIndex = (m_selectedIndex -1 +7) %7;
	try
	{
		GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
		TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
		std::string s = GetStatusString();
		//cout << "TerrainManager: SetText with '" << s << "'\n";
		if (txt) txt->SetText(s);
	}
	catch (...) {}
}

void TerrainManager::IncreaseSelectedParameter()
{
	switch (m_selectedIndex)
	{
	case 0: ApplyChunkDelta(0, +1); break;
	case 1: ApplyChunkDelta(1, +1); break;
	case 2: m_noiseScale = clampT<float>(m_noiseScale +0.01f, m_noiseScaleMin, m_noiseScaleMax); break;
	case 3: // increment height by one voxel (treated as one unit)
		m_heightMultiplier = clampT<float>(m_heightMultiplier +1.0f, m_heightMultiplierMin, m_heightMultiplierMax);
		break;
	case 4: // randomise seed
	{
		m_seed = rand();
		PerlinNoise::SetSeed(m_seed);
		BuildChunks();
		break;
	}
	case 5:
		m_hillWeight = clampT<float>(m_hillWeight +0.05f, m_hillWeightMin, m_hillWeightMax);
		break;
	case 6:
		m_depthBlend = clampT<float>(m_depthBlend +0.05f, m_depthBlendMin, m_depthBlendMax);
		break;
	default: break;
	}

	try {
		GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
		TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
		std::string s = GetStatusString();
		//cout << "TerrainManager: SetText with '" << s << "'\n";
		if (txt) txt->SetText(s);
	} catch (...) {}
}

void TerrainManager::DecreaseSelectedParameter()
{
	switch (m_selectedIndex)
	{
	case 0: ApplyChunkDelta(0, -1); break;
	case 1: ApplyChunkDelta(1, -1); break;
	case 2: m_noiseScale = clampT<float>(m_noiseScale -0.01f, m_noiseScaleMin, m_noiseScaleMax); break;
	case 3: // decrement height by one voxel (treated as one unit)
		m_heightMultiplier = clampT<float>(m_heightMultiplier -1.0f, m_heightMultiplierMin, m_heightMultiplierMax);
		break;
	case 4: // randomise seed
	{
		m_seed = rand();
		PerlinNoise::SetSeed(m_seed);
		BuildChunks();
		break;
	}
	case 5:
		m_hillWeight = clampT<float>(m_hillWeight -0.05f, m_hillWeightMin, m_hillWeightMax);
		break;
	case 6:
		m_depthBlend = clampT<float>(m_depthBlend -0.05f, m_depthBlendMin, m_depthBlendMax);
		break;
	default: break;
	}

	try {
		GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
		TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
		std::string s = GetStatusString();
		//cout << "TerrainManager: SetText with '" << s << "'\n";
		if (txt) txt->SetText(s);
	} catch (...) {}
}

void TerrainManager::IncreaseSelectedParameterBy(float amount)
{
	// If amount is zero, caller intends to stop continuous change — do not trigger discrete chunk taps
	if (amount ==0.0f)
	{
		if (m_selectedIndex ==0)
		{
			m_accumulators[0] =0.0f;
			m_residuals[0] =0.0f;
			return;
		}
		if (m_selectedIndex ==1)
		{
			m_accumulators[1] =0.0f;
			m_residuals[1] =0.0f;
			return;
		}
		m_accumulators[m_selectedIndex] =0.0f;
		return;
	}

	if (m_selectedIndex ==0)
	{
		if (ApplyChunkDelta(0, +1)) {
			BuildChunks();
			try {
				GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
				TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
				std::string s = GetStatusString();
				// cout << "TerrainManager: SetText with '" << s << "'\n";
				if (txt) {
					txt->SetText(s);
				}
			} catch (...) {}
		}
		return;
	}

	if (m_selectedIndex ==1)
	{
		if (ApplyChunkDelta(1, +1)) {
			BuildChunks();
			try {
				GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
				TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
				std::string s = GetStatusString();
				// cout << "TerrainManager: SetText with '" << s << "'\n";
				if (txt) txt->SetText(s);
			} catch (...) {}
		}
		return;
	}

	if (m_selectedIndex ==4)
	{
		// For held up behaviour also randomise repeatedly
		m_seed = rand();
		PerlinNoise::SetSeed(m_seed);
		BuildChunks();
		try {
			GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
			TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
			std::string s = GetStatusString();
			// cout << "TerrainManager: SetText with '" << s << "'\n";
			if (txt) txt->SetText(s);
		} catch (...) {}
		return;
	}

	m_accumulators[m_selectedIndex] = amount * m_rates[m_selectedIndex];
}

void TerrainManager::DecreaseSelectedParameterBy(float amount)
{
	// If amount is zero, caller intends to stop continuous change 
	if (amount ==0.0f)
	{
		if (m_selectedIndex ==0)
		{
			m_accumulators[0] =0.0f;
			m_residuals[0] =0.0f;
			return;
		}
		if (m_selectedIndex ==1)
		{
			m_accumulators[1] =0.0f;
			m_residuals[1] =0.0f;
			return;
		}
		m_accumulators[m_selectedIndex] =0.0f;
		return;
	}

	if (m_selectedIndex ==0)
	{
		if (ApplyChunkDelta(0, -1)) {
			BuildChunks();
			try {
				GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
				TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
				std::string s = GetStatusString();
				// cout << "TerrainManager: SetText with '" << s << "'\n";
				if (txt) txt->SetText(s);
			} catch (...) {}
		}
		return;
	}

	if (m_selectedIndex ==1)
	{
		if (ApplyChunkDelta(1, -1)) {
			BuildChunks();
			try {
				GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
				TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
				std::string s = GetStatusString();
				// cout << "TerrainManager: SetText with '" << s << "'\n";
				if (txt) txt->SetText(s);
			} catch (...) {}
		}
		return;
	}

	if (m_selectedIndex ==4)
	{
		// For held down behaviour also randomise repeatedly
		m_seed = rand();
		PerlinNoise::SetSeed(m_seed);
		BuildChunks();
		try {
			GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
			TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
			std::string s = GetStatusString();
			// cout << "TerrainManager: SetText with '" << s << "'\n";
			if (txt) txt->SetText(s);
		} catch (...) {}
		return;
	}

	m_accumulators[m_selectedIndex] = -amount * m_rates[m_selectedIndex];
}

bool TerrainManager::ApplyChunkDelta(int axis, int delta)
{
	// Simplified: apply the delta immediately (clamped) and return true if value changed.
	if (axis <0 || axis >1) return false;

	if (axis ==0)
	{
		int old = m_numChunksX;
		m_numChunksX = clampT<int>(m_numChunksX + delta, m_numChunksMin, m_numChunksMax);
		// clear any accumulators/residuals for chunk axis
		m_accumulators[0] =0.0f;
		m_residuals[0] =0.0f;
		if (m_numChunksX != old)
		{
			// mark that we've changed this frame (keeps older semantics)
			m_chunkChangedThisFrame[axis] = true;
			return true;
		}
		return false;
	}
	else
	{
		int old = m_numChunksZ;
		m_numChunksZ = clampT<int>(m_numChunksZ + delta, m_numChunksMin, m_numChunksMax);
		m_accumulators[1] =0.0f;
		m_residuals[1] =0.0f;
		if (m_numChunksZ != old)
		{
			m_chunkChangedThisFrame[axis] = true;
			return true;
		}
		return false;
	}
}

std::string TerrainManager::GetStatusString() const
{
	char buf[128];
	switch (m_selectedIndex)
	{
	case 0:
		sprintf_s(buf, "ChunksX: %d", m_numChunksX);
		break;
	case 1:
		sprintf_s(buf, "ChunksZ: %d", m_numChunksZ);
		break;
	case 2:
		sprintf_s(buf, "Noise: %.4f", m_noiseScale);
		break;
	case 3:
		// show height in integer voxels
		sprintf_s(buf, "Height (voxels): %d", static_cast<int>(m_heightMultiplier));
		break;
	case 4:
		sprintf_s(buf, "Seed: %d", m_seed);
		break;
	case 5:
		sprintf_s(buf, "HillWeight: %.4f", m_hillWeight);
		break;
	case 6:
		sprintf_s(buf, "DepthBlend: %.4f", m_depthBlend);
		break;
	default:
		sprintf_s(buf, "");
		break;
	}
	return std::string(buf);
}