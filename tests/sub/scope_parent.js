/* 阶段17 第八片：这个文件位于 tests/sub/，它的裸名 import 由 importmap 的
 * scopes["./sub/"] 命中（引用方 URL 以 …/tests/sub/ 开头），映射到页面目录下的 modern_mod.js。 */
import { tag, twice } from "scoped";

export const scopedTag = tag;
export const scopedTwice = twice(7);
