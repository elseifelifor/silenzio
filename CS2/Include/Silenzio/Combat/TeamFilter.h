#pragma once
namespace Silenzio {
inline bool IsEnemyTeam(int localTeam, int candidateTeam) {
    return localTeam > 0 && candidateTeam > 0 && localTeam != candidateTeam;
}
}
