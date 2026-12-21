#pragma once
namespace Silenzio {
struct WeaponName { int defindex; const char* name; };
inline constexpr WeaponName kWeaponNames[] = {
 {1,"Desert Eagle"},{2,"Dual Berettas"},{3,"Five-SeveN"},{4,"Glock-18"},{7,"AK-47"},
 {8,"AUG"},{9,"AWP"},{10,"FAMAS"},{11,"G3SG1"},{13,"Galil AR"},{14,"M249"},
 {16,"M4A4"},{17,"MAC-10"},{19,"P90"},{20,"MP5-SD"},{23,"MP7"},{24,"UMP-45"},
 {25,"XM1014"},{26,"PP-Bizon"},{27,"MAG-7"},{28,"Negev"},{29,"Sawed-Off"},
 {30,"Tec-9"},{32,"P2000"},{33,"MP9"},{34,"Nova"},{35,"P250"},{38,"SCAR-20"},
 {39,"SG 553"},{40,"SSG 08"},{60,"M4A1-S"},{61,"USP-S"},{63,"CZ75-Auto"},{64,"R8 Revolver"}
};
inline const char* WeaponNameForDefIndex(int index) {
    for (const auto& item : kWeaponNames) if (item.defindex==index) return item.name;
    return "";
}
inline bool IsDroppedWeaponCandidate(int defindex, bool hasPosition, bool hasOwner, bool heldByPlayer) {
    return WeaponNameForDefIndex(defindex)[0] != '\0' && hasPosition && !hasOwner && !heldByPlayer;
}
}
