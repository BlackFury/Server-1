"""Compile the two production WorldMap methods with a small portable world fixture."""
from pathlib import Path
import argparse
import subprocess
import tempfile

args = argparse.ArgumentParser()
args.add_argument("server", type=Path)
args.add_argument("library", type=Path)
args.add_argument("--compiler", default="clang++")
cfg = args.parse_args()
root = cfg.server.resolve() / "T4C Server"
body = (root / "WorldMap.cpp").read_bytes().decode("latin1")
body = body[body.index("BOOL WorldMap::GetCollisionPos"):]
fixture = r'''
#include "RustCollision.h"
#include <cassert>
#define DIVIDER 2
using BOOL = int;
const BOOL TRUE = 1, FALSE = 0;
enum UnitType { U_PC, U_NPC, U_OBJECT };
struct Unit { UnitType type; UnitType GetType() const { return type; } };
struct WorldPos {
    int X, Y, world;
    bool operator==(const WorldPos& p) const { return X == p.X && Y == p.Y && world == p.world; }
};
struct Bucket {
    Unit *cells[16][16]{};
    Unit *ViewTopUnit(int x, int y) { return cells[x][y]; }
};
class WorldMap {
public:
    bool blocks[16][16]{};
    Bucket *WorldUnits[4][4]{};
    bool IsValidPosition(WorldPos p) { return p.X >= 0 && p.X < 16 && p.Y >= 0 && p.Y < 16; }
    bool QueryAreaType(WorldPos p) { return blocks[p.X][p.Y]; }
    bool IsCollideArea(bool b) { return b; }
    void Lock() {}
    void Unlock() {}
    BOOL GetCollisionPos(WorldPos, WorldPos, WorldPos*, Unit**, bool, bool);
    bool AttackBlockTest(WorldPos, WorldPos, WorldPos*);
};
'''
checks = r'''
int main() {
    WorldMap m;
    Bucket bucket;
    Unit pc{U_PC}, npc{U_NPC}, door{U_OBJECT};
    const WorldPos origin{1,2,7}, target{9,2,7}, invalid{-1,2,7};
    WorldPos out{};
    Unit *hit = nullptr;
    m.blocks[4][2] = m.blocks[5][2] = m.blocks[6][2] = true;
    m.WorldUnits[1][0] = &bucket;
    bucket.cells[4][2] = &pc;
    bucket.cells[5][2] = &npc;
    bucket.cells[6][2] = &door;
    assert(m.GetCollisionPos(origin,target,&out,&hit,true,true));
    assert(out.X == 4 && out.world == 7 && hit == &pc);
    assert(m.GetCollisionPos(origin,target,&out,&hit,false,true));
    assert(out.X == 5 && hit == &npc);
    assert(m.GetCollisionPos(origin,target,&out,&hit,false,false));
    assert(out.X == 6 && hit == &door);
    assert(m.AttackBlockTest(origin,target,&out) && out.X == 6);
    bucket.cells[6][2] = nullptr;
    assert(m.AttackBlockTest(origin,target,&out) && out.X == 6);
    m.blocks[6][2] = false;
    assert(!m.AttackBlockTest(origin,target,&out) && out == target);
    assert(!m.GetCollisionPos(origin,target,&out,&hit,false,false));
    assert(out == target && hit == nullptr);
    assert(!m.GetCollisionPos(invalid,target,&out,&hit,true,true) && out == target);
}
'''
with tempfile.TemporaryDirectory(prefix="t4c-raccord-") as tmp:
    test = Path(tmp) / "raccord.cpp"
    binary = Path(tmp) / "raccord"
    test.write_text(fixture + body + "\n" + checks)
    subprocess.run([cfg.compiler, "-std=c++14", "-Wall", "-Wextra", "-Werror",
                    "-I", str(root), str(test), str(cfg.library.resolve()),
                    "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print("Raccord WorldMap valide : filtres personnages/PNJ, porte, mur, trajet libre et position invalide.")
