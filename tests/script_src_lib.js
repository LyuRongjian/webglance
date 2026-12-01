// Phase 17, first phase: extra-chain script samples.
// Loaded by tests/ script_src.html with <script src="script_src_lib.js">,
// Check three things: read the file on a relative path, share a global picture with an inline script, change DOM and trigger reconstruction.
// 阶段17 第一片：外链脚本样本。
// 由 tests/script_src.html 用 <script src="script_src_lib.js"> 加载，
// 验证三件事：能按相对路径读到文件、与内联脚本共用一个全局、改 DOM 会触发重建。
document.getElementById("r1").textContent = "外链 1：2 + 3 = " + (2 + 3);
globalThis.__s17 = "外链一设的全局变量";