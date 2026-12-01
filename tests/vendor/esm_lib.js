// Phase 17 Third acceptance: first tier module (name export + export one more)
// 阶段17 第三片验收用：第一层模块（命名导出 + 再导出一层）
export const tag = 'esm_lib.js';
export function sum(a, b) { return a + b; }
export { deep } from './esm_lib2.js';
