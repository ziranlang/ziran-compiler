import { OnTick, OnAdjust, OnCommand_boost } from "./dispatch.script";
import { print } from "ziran";

OnTick();
const score = { v: 4 };
OnAdjust(score, 3);
print(score.v);
OnCommand_boost(1, 25);
