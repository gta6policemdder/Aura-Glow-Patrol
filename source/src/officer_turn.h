#pragma once
#include "manner.h"
#include <cmath>
namespace manner {
inline void face(const Ped& who, const Entity& subject) {
    const Vector3 a=game::pos(who), b=game::pos(subject);
    const float dx=b.x-a.x,dy=b.y-a.y;
    if(dx*dx+dy*dy<.25f) return;
    float heading=std::atan2(-dx,dy)*57.29578f;
    if(heading<0) heading+=360.f;
    if(turnNeeded(heading-game::heading(who)))
        TASK::TASK_TURN_PED_TO_FACE_ENTITY(who,subject,1800,0.f,0.f,0.f);
}
}
