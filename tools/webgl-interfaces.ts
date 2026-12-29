import { print } from "ziran";

const gl = document.createElement("canvas").getContext("webgl2")!;
const buffer: WebGLBuffer = gl.createBuffer()!;
const shader: WebGLShader = gl.createShader(gl.VERTEX_SHADER)!;
const program: WebGLProgram = gl.createProgram()!;
print(buffer instanceof WebGLBuffer, shader instanceof WebGLShader);
print(program instanceof WebGLProgram, buffer instanceof WebGLProgram);
print(Object.getPrototypeOf(buffer) === WebGLBuffer.prototype);
print(gl.createFramebuffer() instanceof WebGLFramebuffer);
print(gl.createRenderbuffer() instanceof WebGLRenderbuffer);
print(gl.createTexture() instanceof WebGLTexture);
print(gl.createSampler() instanceof WebGLSampler);
print(gl.createQuery() instanceof WebGLQuery);
print(gl.createVertexArray() instanceof WebGLVertexArrayObject);
print(gl.createTransformFeedback() instanceof WebGLTransformFeedback);
print(gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0) instanceof WebGLSync);
print(WebGLActiveInfo.prototype.constructor === WebGLActiveInfo);
print(WebGLUniformLocation.prototype.constructor === WebGLUniformLocation);
