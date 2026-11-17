import { label } from './s41_dep.js';

document.getElementById('out').textContent = '静态模块：' + label;

import('/s41_dyn.js').then(function (m) {
    document.getElementById('dyn').textContent = '动态模块：' + m.dyn;
}).catch(function (e) {
    document.getElementById('dyn').textContent = '动态模块失败：' + e;
});
