import { viewport } from "ziran";

const windowSize = viewport();
const maximized: boolean = windowSize.maximized;
const fullscreen: boolean = windowSize.fullscreen;
const focused: boolean = windowSize.focused;
const width: number = windowSize.width;
const height: number = windowSize.height;
