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
				// allow hill weight to vary freely at runtime (no clamping)
				float hillWeight = m_hillWeight;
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

	// Apply held-press accumulators as discrete taps at a fixed repeat rate
	float dt = _GS ? _GS->m_dt :0.0f;
	bool anyChanged = false;

	const float HOLD_INTERVAL =0.5f; // seconds between repeated taps when holding (2 Hz)

	if (dt >0.0f)
	{
		// Process all parameter accumulators (we treat each held input as a repeated discrete tap)
		for (int i =0; i < PARAM_COUNT; ++i)
		{
			if (i ==4) // seed: handled separately in input methods; do not autoupdate here
				continue;
			if (m_accumulators[i] ==0.0f)
				continue;

			// accumulate elapsed time for this held parameter
			m_residuals[i] += dt;
			int steps = static_cast<int>(std::floor(m_residuals[i] / HOLD_INTERVAL));
			if (steps <=0)
				continue;
			// consume the time used by the applied steps
			m_residuals[i] -= steps * HOLD_INTERVAL;

			float dir = (m_accumulators[i] >0.0f) ?1.0f : -1.0f;

			// apply 'steps' discrete increments for this parameter
			if (i ==0 || i ==1)
			{
				// chunk count axes: apply discrete deltas and rebuild once if changed
				bool anyChunkChanged = false;
				for (int s =0; s < steps; ++s)
				{
					if (ApplyChunkDelta(i, static_cast<int>(dir)))
						anyChunkChanged = true;
				}
				if (anyChunkChanged)
				{
					BuildChunks();
					try
					{
						GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
						TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
						std::string s = GetStatusString();
						if (txt) txt->SetText(s);
					}
					catch (...) {}
				}
			}
			else if (i ==2)
			{
				// noise scale: step =0.01
				for (int s =0; s < steps; ++s)
				{
					float old = m_noiseScale;
					m_noiseScale = clampT<float>(m_noiseScale + dir *0.01f, m_noiseScaleMin, m_noiseScaleMax);
					if (fabsf(m_noiseScale - old) >1e-6f) anyChanged = true;
				}
			}
			else if (i ==3)
			{
				// height multiplier: step =1 voxel
				for (int s =0; s < steps; ++s)
				{
					float old = m_heightMultiplier;
					m_heightMultiplier = clampT<float>(m_heightMultiplier + dir *1.0f, m_heightMultiplierMin, m_heightMultiplierMax);
					if (fabsf(m_heightMultiplier - old) >1e-6f) anyChanged = true;
				}
			}
			else if (i ==5)
			{
				// hill weight: discrete0.05 steps, no clamping
				for (int s =0; s < steps; ++s)
				{
					float old = m_hillWeight;
					m_hillWeight = m_hillWeight + dir *0.05f;
					if (fabsf(m_hillWeight - old) >1e-6f) anyChanged = true;
				}
			}
			else if (i ==6)
			{
				// depth blend: discrete0.05 steps, no clamping
				for (int s =0; s < steps; ++s)
				{
					float old = m_depthBlend;
					m_depthBlend = m_depthBlend + dir *0.05f;
					if (fabsf(m_depthBlend - old) >1e-6f) anyChanged = true;
				}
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
	bool needRebuild = false;
	switch (m_selectedIndex)
	{
	case 0:
		if (ApplyChunkDelta(0, +1)) needRebuild = true;
		break;
	case 1:
		if (ApplyChunkDelta(1, +1)) needRebuild = true;
		break;
	case 2:
		m_noiseScale = clampT<float>(m_noiseScale +0.01f, m_noiseScaleMin, m_noiseScaleMax);
		needRebuild = true;
		break;
	case 3: // increment height by one voxel (treated as one unit)
		m_heightMultiplier = clampT<float>(m_heightMultiplier +1.0f, m_heightMultiplierMin, m_heightMultiplierMax);
		needRebuild = true;
		break;
	case 4: // randomise seed
	{
		m_seed = rand();
		PerlinNoise::SetSeed(m_seed);
		needRebuild = true;
		break;
	}
	case 5:
		// allow hill weight to increase without clamp
		m_hillWeight = m_hillWeight +0.05f;
		needRebuild = true;
		break;
	case 6:
		// allow depth blend to increase without clamp
		m_depthBlend = m_depthBlend +0.05f;
		needRebuild = true;
		break;
	default: break;
	}

	if (needRebuild)
	{
		BuildChunks();
		try {
			GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
			TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
			std::string s = GetStatusString();
			if (txt) txt->SetText(s);
		} catch (...) {}
	}
	else
	{
		try {
			GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
			TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
			std::string s = GetStatusString();
			if (txt) txt->SetText(s);
		} catch (...) {}
	}
}

void TerrainManager::DecreaseSelectedParameter()
{
	bool needRebuild = false;
	switch (m_selectedIndex)
	{
	case 0:
		if (ApplyChunkDelta(0, -1)) needRebuild = true;
		break;
	case 1:
		if (ApplyChunkDelta(1, -1)) needRebuild = true;
		break;
	case 2:
		m_noiseScale = clampT<float>(m_noiseScale -0.01f, m_noiseScaleMin, m_noiseScaleMax);
		needRebuild = true;
		break;
	case 3: // decrement height by one voxel (treated as one unit)
		m_heightMultiplier = clampT<float>(m_heightMultiplier -1.0f, m_heightMultiplierMin, m_heightMultiplierMax);
		needRebuild = true;
		break;
	case 4: // randomise seed
	{
		m_seed = rand();
		PerlinNoise::SetSeed(m_seed);
		needRebuild = true;
		break;
	}
	case 5:
		// allow hill weight to decrease without clamp
		m_hillWeight = m_hillWeight -0.05f;
		needRebuild = true;
		break;
	case 6:
		// allow depth blend to decrease without clamp
		m_depthBlend = m_depthBlend -0.05f;
		needRebuild = true;
		break;
	default: break;
	}

	if (needRebuild)
	{
		BuildChunks();
		try {
			GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
			TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
			std::string s = GetStatusString();
			if (txt) txt->SetText(s);
		} catch (...) {}
	}
	else
	{
		try {
			GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
			TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
			std::string s = GetStatusString();
			if (txt) txt->SetText(s);
		} catch (...) {}
	}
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

	if (m_selectedIndex ==0 || m_selectedIndex ==1)
	{
		// treat as immediate tap and then start hold repeat
		if (ApplyChunkDelta(m_selectedIndex, +1))
		{
			BuildChunks();
			try {
				GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
				TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
				std::string s = GetStatusString();
				if (txt) txt->SetText(s);
			} catch (...) {}
		}
		// set accumulator for hold repeating (preserve sign)
		m_accumulators[m_selectedIndex] = (amount >0.0f) ?1.0f : -1.0f;
		return;
	}

	if (m_selectedIndex ==4)
	{
		// For held up behaviour randomise once on entry and then keep randomising at hold rate
		m_seed = rand();
		PerlinNoise::SetSeed(m_seed);
		BuildChunks();
		try {
			GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
			TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
			std::string s = GetStatusString();
			if (txt) txt->SetText(s);
		} catch (...) {}
		// set accumulator so Tick will continue to randomise during hold
		m_accumulators[m_selectedIndex] = (amount >0.0f) ?1.0f : -1.0f;
		return;
	}

	// for other parameters, perform immediate change and set accumulator for repeated taps
	// do an immediate change equivalent to one tap
	switch (m_selectedIndex)
	{
	case 2: m_noiseScale = clampT<float>(m_noiseScale + ((amount>0.0f)?0.01f:-0.01f), m_noiseScaleMin, m_noiseScaleMax); break;
	case 3: m_heightMultiplier = clampT<float>(m_heightMultiplier + ((amount>0.0f)?1.0f:-1.0f), m_heightMultiplierMin, m_heightMultiplierMax); break;
	case 5: m_hillWeight = m_hillWeight + ((amount>0.0f)?0.05f:-0.05f); break;
	case 6: m_depthBlend = m_depthBlend + ((amount>0.0f)?0.05f:-0.05f); break;
	default: break;
	}
	m_accumulators[m_selectedIndex] = (amount >0.0f) ?1.0f : -1.0f;
}

void TerrainManager::DecreaseSelectedParameterBy(float amount)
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

	if (m_selectedIndex ==0 || m_selectedIndex ==1)
	{
		// immediate tap then start hold repeat in negative direction
		if (ApplyChunkDelta(m_selectedIndex, -1))
		{
			BuildChunks();
			try {
				GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
				TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
				std::string s = GetStatusString();
				if (txt) txt->SetText(s);
			} catch (...) {}
		}
		m_accumulators[m_selectedIndex] = -1.0f;
		return;
	}

	if (m_selectedIndex ==4)
	{
		// immediate randomise and then hold repeat
		m_seed = rand();
		PerlinNoise::SetSeed(m_seed);
		BuildChunks();
		try {
			GameObject2D* go2d = m_game->GetGO2DByNameSafe("TEST");
			TextGO2D* txt = dynamic_cast<TextGO2D*>(go2d);
			std::string s = GetStatusString();
			if (txt) txt->SetText(s);
		} catch (...) {}
		m_accumulators[m_selectedIndex] = -1.0f;
		return;
	}

	// for other parameters, perform immediate change and set accumulator for repeated taps
	switch (m_selectedIndex)
	{
	case 2: m_noiseScale = clampT<float>(m_noiseScale -0.01f, m_noiseScaleMin, m_noiseScaleMax); break;
	case 3: m_heightMultiplier = clampT<float>(m_heightMultiplier -1.0f, m_heightMultiplierMin, m_heightMultiplierMax); break;
	case 5: m_hillWeight = m_hillWeight -0.05f; break;
	case 6: m_depthBlend = m_depthBlend -0.05f; break;
	default: break;
	}
	m_accumulators[m_selectedIndex] = -1.0f;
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
		sprintf_s(buf, "HillWeight: %.2f", m_hillWeight);
		break;
	case 6:
		sprintf_s(buf, "DepthBlend: %.2f", m_depthBlend);
		break;
	default:
		sprintf_s(buf, "");
		break;
	}
	return std::string(buf);
}