import { viewport } from "ziran";

const windowSize = viewport();
const maximized: boolean = windowSize.maximized;
const width: number = windowSize.width;
const height: number = windowSize.height;
