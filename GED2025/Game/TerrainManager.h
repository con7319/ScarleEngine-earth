#pragma once
#include "TerrainChunk.h"
#include "GameObject.h"
#include <vector>
#include <string>
#include <algorithm>
#include <chrono>

struct GameState;
struct DrawData;

class TerrainManager : public GameObject
{
public:
    TerrainManager();
    ~TerrainManager();

    // Setup the terrain (Generates data and creates Chunks)
    void Init(ID3D11Device* _GD, IEffectFactory* _EF, Game* _gam) override;

    void Tick(GameState* _GD) override;
    void Draw(DrawData* _DD) override;

    // Methods callable from Game when keys are pressed
    void SelectNextParameter();
    void SelectPrevParameter();
    void IncreaseSelectedParameter();
    void DecreaseSelectedParameter();

    // Continuous change API (amount is change per second * deltaTime)
    void IncreaseSelectedParameterBy(float amount);
    void DecreaseSelectedParameterBy(float amount);

    // Return human readable status for UI (only selected param and value)
    std::string GetStatusString() const;

private:
    std::vector<TerrainChunk*> m_chunks;

    // Adjustable runtime parameters
    int m_numChunksX = 4;
    int m_numChunksZ = 4;
    float m_noiseScale = 0.1f;
    float m_heightMultiplier = 10.0f;
    int m_seed = 12345;

    // Additional tunables exposed for runtime tweaking
    float m_hillWeight = 0.55f; // how much broad hills influence final height (0..1+)
    float m_depthBlend = 0.35f; // fraction of remaining chunk depth to allow below height multiplier (0..1+)

    // accumulators for continuous changes (active rate in units/sec)
    static const int PARAM_COUNT = 7; //0..6
    float m_accumulators[PARAM_COUNT] = {0.0f};

    // residuals for integer parameter fractional accumulation
    float m_residuals[PARAM_COUNT] = {0.0f};

    // rates (units per second) used when holding keys - tuned for smoother changes
    float m_rates[PARAM_COUNT] = {1.0f, 1.0f, 0.05f, 4.0f, 0.0f, 0.1f, 0.1f};

    // limits
    int m_numChunksMin = 1;
    int m_numChunksMax = 8;
    float m_noiseScaleMin = 0.001f;
    float m_noiseScaleMax = 10.0f;
    float m_heightMultiplierMin = 1.0f;
    float m_heightMultiplierMax = 256.0f;
    float m_hillWeightMin = 0.0f;
    float m_hillWeightMax = 3.0f; // increased upper limit to allow stronger bias
    float m_depthBlendMin = 0.0f;
    float m_depthBlendMax = 2.0f; // increased upper limit; values >1 may be constrained by chunk height

    // Stored pointers for rebuild
    ID3D11Device* m_device = nullptr;
    IEffectFactory* m_fxFactory = nullptr;
    Game* m_game = nullptr;

    // UI selection
    int m_selectedIndex = 0; //0=numChunksX,1=numChunksZ,2=noiseScale,3=heightMultiplier,4=seed,5=hillWeight,6=depthBlend

    // Debounce rebuilds so holding keys doesn't rebuild every frame
    bool m_rebuildPending = false;
    float m_rebuildTimer = 0.0f;
    float m_rebuildCooldown = 0.05f; // seconds (reduced for snappier feedback)

    // Debounce taps for chunk changes to avoid repeated increments when input system calls hold repeatedly
    std::chrono::steady_clock::time_point m_lastChunkTapTime[2] = { std::chrono::steady_clock::time_point::min(), std::chrono::steady_clock::time_point::min() };
    int m_chunkTapDebounceMs = 50; // milliseconds

    // Debounce taps for seed changes
    std::chrono::steady_clock::time_point m_lastSeedTapTime = std::chrono::steady_clock::time_point::min();
    int m_seedTapDebounceMs = 250; // milliseconds

    // Per-frame flags to ensure at most one chunk change per frame per axis
    bool m_chunkChangedThisFrame[2] = { false, false };

    void BuildChunks();
    void ClearChunks();

    // Apply +1/-1 to chunk axis0 or1, returns true if applied (respects debounce and clamps)
    bool ApplyChunkDelta(int axis, int delta);
};