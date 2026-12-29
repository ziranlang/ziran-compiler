import { OnTick, OnChange } from "./callbacks.Script";
import { print } from "ziran";

const flag = { v: false };
OnTick();
OnChange(3, flag);
print(flag.v);
OnTick();
OnChange(3, flag);
print(flag.v);
