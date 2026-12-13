#pragma once
#include "Core/GameState.h"

class NeuroMarbles;

enum class EActionRegistry
{
    Register,
    Unregister
};

void RegisterAnAction(EActionRegistry operation, ENeuroState previousStage, ENeuroState currentStage, NeuroMarbles& client);
