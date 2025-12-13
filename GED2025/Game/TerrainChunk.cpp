#include "pch.h"
#include "TerrainChunk.h"
#include <vector>
#include <algorithm>

TerrainChunk::TerrainChunk()
{
    // Initialize map to empty
    for (int x = 0; x < CHUNK_WIDTH; x++)
        for (int y = 0; y < CHUNK_HEIGHT; y++)
            for (int z = 0; z < CHUNK_DEPTH; z++)
                m_voxelMap[x][y][z] = 0;

    m_VertexBuffer = nullptr;
    m_IndexBuffer = nullptr;
    m_numPrims = 0;
}

TerrainChunk::~TerrainChunk()
{
    // VBGO destructor will release buffers
}

void TerrainChunk::LoadData(int _voxelMap[CHUNK_WIDTH][CHUNK_HEIGHT][CHUNK_DEPTH], Vector3 _worldPos)
{
    // Copy data
    for (int x = 0; x < CHUNK_WIDTH; x++)
        for (int y = 0; y < CHUNK_HEIGHT; y++)
            for (int z = 0; z < CHUNK_DEPTH; z++)
                m_voxelMap[x][y][z] = _voxelMap[x][y][z];

    m_pos = _worldPos;
}

bool TerrainChunk::IsSolid(int x, int y, int z)
{

    if (x < 0 || x >= CHUNK_WIDTH) return false;
    if (y < 0 || y >= CHUNK_HEIGHT) return false;
    if (z < 0 || z >= CHUNK_DEPTH) return false;

    return m_voxelMap[x][y][z] > 0;
}

void TerrainChunk::Init(ID3D11Device* _GD, IEffectFactory* _EF, Game* _gam)
{
    std::vector<myVertex> vertices;
    std::vector<UINT> indices; // use32-bit indices for large chunks

    // Helper lambda to push a face (two triangles) for a given quad
    auto pushFace = [&](const myVertex& v0, const myVertex& v1, const myVertex& v2, const myVertex& v3)
    {
        UINT base = (UINT)vertices.size();
        vertices.push_back(v0);
        vertices.push_back(v1);
        vertices.push_back(v2);
        vertices.push_back(v3);
        // two triangles: (0,1,2) and (2,1,3) - ensure winding matches existing code (FrontCounterClockwise = true)
        indices.push_back(base + 0);
        indices.push_back(base + 1);
        indices.push_back(base + 2);

        indices.push_back(base + 2);
        indices.push_back(base + 1);
        indices.push_back(base + 3);
    };

    // Iterate through every voxel position in this chunk
    for (int x = 0; x < CHUNK_WIDTH; x++)
    {
        for (int y = 0; y < CHUNK_HEIGHT; y++)
        {
            for (int z = 0; z < CHUNK_DEPTH; z++)
            {
                // If this voxel is solid
                if (m_voxelMap[x][y][z] > 0)
                {
                    // For each face that is visible, emit a quad
                    float fx = (float)x;
                    float fy = (float)y;
                    float fz = (float)z;
                    float s = VOXEL_SCALE * 0.5f; // cube centered at voxel

                    // compute base colors: use world-space height to determine a gradient
                    float worldVoxelY = m_pos.y + fy * VOXEL_SCALE;
                    float baseY = m_pos.y;
                    float maxY = m_pos.y + (CHUNK_HEIGHT - 1) * VOXEL_SCALE;
                    float t = 0.0f;
                    if (maxY > baseY)
                    {
                        t = (worldVoxelY - baseY) / (maxY - baseY);
                        t = std::max(0.0f, std::min(1.0f, t));
                    }

                    // Colors for interpolation: low (sand), mid (grass), high (rock/snow)
                    const float lowR = 0.55f, lowG = 0.42f, lowB = 0.27f;
                    const float midR = 0.13f, midG = 0.55f, midB = 0.13f;
                    const float highR = 0.85f, highG = 0.85f, highB = 0.9f;

                    float hr, hg, hb;
                    if (t < 0.5f)
                    {
                        float a = t / 0.5f; //0..1 between low and mid
                        hr = lowR * (1.0f - a) + midR * a;
                        hg = lowG * (1.0f - a) + midG * a;
                        hb = lowB * (1.0f - a) + midB * a;
                    }
                    else
                    {
                        float a = (t - 0.5f) / 0.5f; //0..1 between mid and high
                        hr = midR * (1.0f - a) + highR * a;
                        hg = midG * (1.0f - a) + highG * a;
                        hb = midB * (1.0f - a) + highB * a;
                    }

                    bool alt = ((x + z) & 1) != 0;
                    // increase checker contrast to make cell borders more visible
                    float checkerMul = alt ? 1.15f : 0.75f;

                    // Precompute a simple ambient-occlusion-like factor based on neighbouring voxels at the same level
                    int neigh = 0;
                    neigh += IsSolid(x - 1, y, z) ? 1 : 0;
                    neigh += IsSolid(x + 1, y, z) ? 1 : 0;
                    neigh += IsSolid(x, y, z - 1) ? 1 : 0;
                    neigh += IsSolid(x, y, z + 1) ? 1 : 0;
                    neigh += IsSolid(x - 1, y, z - 1) ? 1 : 0;
                    neigh += IsSolid(x - 1, y, z + 1) ? 1 : 0;
                    neigh += IsSolid(x + 1, y, z - 1) ? 1 : 0;
                    neigh += IsSolid(x + 1, y, z + 1) ? 1 : 0;
                    // clamp influence (we don't want total black)
                    float ao = 1.0f - 0.12f * std::min(neigh, 6);
                    ao = std::max(0.45f, ao);

                    // Top (+Y)
                    if (!IsSolid(x, y + 1, z))
                    {
                        myVertex v0, v1, v2, v3;
                        // define a quad in CCW order when looking at the face
                        v0.Pos = Vector3(fx - s, fy + s, fz - s);
                        v1.Pos = Vector3(fx - s, fy + s, fz + s);
                        v2.Pos = Vector3(fx + s, fy + s, fz - s);
                        v3.Pos = Vector3(fx + s, fy + s, fz + s);
                        Vector3 n = Vector3(0, 1, 0);
                        v0.Norm = v1.Norm = v2.Norm = v3.Norm = n;
                        // apply checker, AO, and keep top bright
                        Color c = Color(hr * checkerMul * ao, hg * checkerMul * ao, hb * checkerMul * ao, 1.0f);
                        v0.Color = v1.Color = v2.Color = v3.Color = c;
                        v0.texCoord = v1.texCoord = v2.texCoord = v3.texCoord = Vector2::One;
                        pushFace(v0, v1, v2, v3);
                    }

                    // Bottom (-Y)
                    if (!IsSolid(x, y - 1, z))
                    {
                        myVertex v0, v1, v2, v3;
                        v0.Pos = Vector3(fx - s, fy - s, fz + s);
                        v1.Pos = Vector3(fx - s, fy - s, fz - s);
                        v2.Pos = Vector3(fx + s, fy - s, fz + s);
                        v3.Pos = Vector3(fx + s, fy - s, fz - s);
                        Vector3 n = Vector3(0, -1, 0);
                        v0.Norm = v1.Norm = v2.Norm = v3.Norm = n;
                        // darker bottom and include AO
                        Color c = Color((hr * 0.70f) * checkerMul * ao, (hg * 0.70f) * checkerMul * ao, (hb * 0.70f) * checkerMul * ao, 1.0f);
                        v0.Color = v1.Color = v2.Color = v3.Color = c;
                        v0.texCoord = v1.texCoord = v2.texCoord = v3.texCoord = Vector2::One;
                        pushFace(v0, v1, v2, v3);
                    }

                    // Front (-Z)
                    if (!IsSolid(x, y, z - 1))
                    {
                        myVertex v0, v1, v2, v3;
                        v0.Pos = Vector3(fx - s, fy - s, fz - s);
                        v1.Pos = Vector3(fx - s, fy + s, fz - s);
                        v2.Pos = Vector3(fx + s, fy - s, fz - s);
                        v3.Pos = Vector3(fx + s, fy + s, fz - s);
                        Vector3 n = Vector3(0, 0, -1);
                        v0.Norm = v1.Norm = v2.Norm = v3.Norm = n;
                        // slightly darker side and apply AO to emphasize edges
                        Color c = Color((hr * 0.75f) * checkerMul * ao, (hg * 0.75f) * checkerMul * ao, (hb * 0.75f) * checkerMul * ao, 1.0f);
                        v0.Color = v1.Color = v2.Color = v3.Color = c;
                        v0.texCoord = v1.texCoord = v2.texCoord = v3.texCoord = Vector2::One;
                        pushFace(v0, v1, v2, v3);
                    }

                    // Back (+Z)
                    if (!IsSolid(x, y, z + 1))
                    {
                        myVertex v0, v1, v2, v3;
                        v0.Pos = Vector3(fx - s, fy + s, fz + s);
                        v1.Pos = Vector3(fx - s, fy - s, fz + s);
                        v2.Pos = Vector3(fx + s, fy + s, fz + s);
                        v3.Pos = Vector3(fx + s, fy - s, fz + s);
                        Vector3 n = Vector3(0, 0, 1);
                        v0.Norm = v1.Norm = v2.Norm = v3.Norm = n;
                        Color c = Color((hr * 0.75f) * checkerMul * ao, (hg * 0.75f) * checkerMul * ao, (hb * 0.75f) * checkerMul * ao, 1.0f);
                        v0.Color = v1.Color = v2.Color = v3.Color = c;
                        v0.texCoord = v1.texCoord = v2.texCoord = v3.texCoord = Vector2::One;
                        pushFace(v0, v1, v2, v3);
                    }

                    // Left (-X)
                    if (!IsSolid(x - 1, y, z))
                    {
                        myVertex v0, v1, v2, v3;
                        v0.Pos = Vector3(fx - s, fy - s, fz + s);
                        v1.Pos = Vector3(fx - s, fy + s, fz + s);
                        v2.Pos = Vector3(fx - s, fy - s, fz - s);
                        v3.Pos = Vector3(fx - s, fy + s, fz - s);
                        Vector3 n = Vector3(-1, 0, 0);
                        v0.Norm = v1.Norm = v2.Norm = v3.Norm = n;
                        Color c = Color((hr * 0.65f) * checkerMul * ao, (hg * 0.65f) * checkerMul * ao, (hb * 0.65f) * checkerMul * ao, 1.0f);
                        v0.Color = v1.Color = v2.Color = v3.Color = c;
                        v0.texCoord = v1.texCoord = v2.texCoord = v3.texCoord = Vector2::One;
                        pushFace(v0, v1, v2, v3);
                    }

                    // Right (+X)
                    if (!IsSolid(x + 1, y, z))
                    {
                        myVertex v0, v1, v2, v3;
                        v0.Pos = Vector3(fx + s, fy - s, fz - s);
                        v1.Pos = Vector3(fx + s, fy + s, fz - s);
                        v2.Pos = Vector3(fx + s, fy - s, fz + s);
                        v3.Pos = Vector3(fx + s, fy + s, fz + s);
                        Vector3 n = Vector3(1, 0, 0);
                        v0.Norm = v1.Norm = v2.Norm = v3.Norm = n;
                        Color c = Color((hr * 0.65f) * checkerMul * ao, (hg * 0.65f) * checkerMul * ao, (hb * 0.65f) * checkerMul * ao, 1.0f);
                        v0.Color = v1.Color = v2.Color = v3.Color = c;
                        v0.texCoord = v1.texCoord = v2.texCoord = v3.texCoord = Vector2::One;
                        pushFace(v0, v1, v2, v3);
                    }
                }
            }
        }
    }

    if (vertices.empty() || indices.empty())
    {
        // nothing to create
        m_numPrims = 0;
        m_VertexBuffer = nullptr;
        m_IndexBuffer = nullptr;
        return;
    }

    // create GPU buffers
    m_numPrims = (UINT)(indices.size() / 3);

    // Build vertex buffer
    BuildVB(_GD, (int)vertices.size(), vertices.data());

    // Build index buffer using32-bit indices
    BuildIB(_GD, indices.data(), true);
}

void TerrainChunk::Tick(GameState* _GS)
{
    GameObject::Tick(_GS);
}

void TerrainChunk::Draw(DrawData* _DD)
{
    VBGO::Draw(_DD);
}