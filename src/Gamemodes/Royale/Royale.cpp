#include "Core/Common.h"
#include "Gamemodes/GameModes.h"

namespace Mode_Royale
{

    void ProcessAction(NeuroMarbles &client, MarblesGameState &state, const PendingAction& action)
    {
        if (action.HasNeuroResponse)
        {
            client.sendActionResultById(action.ResponseId, false, "Royale mode is not implemented yet.");
        }
    }

    void ProcessIdle(NeuroMarbles &client, MarblesGameState &state, int searchTick)
    {
        // logic here
    }

} // namespace Mode_Royale