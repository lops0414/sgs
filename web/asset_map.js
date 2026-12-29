// 无名杀（noname）美术资源映射表。
// 资源由 scripts/sync_noname_assets.py 从本地无名杀目录复制到 web/assets/ 下：
//   web/assets/generals/<engine general.id>.jpg
//   web/assets/cards/<noname card key>.png
// 图片文件不纳入 Git，执行脚本即可一键复现。

const ASSET_BASE = new URL('./assets/', import.meta.url);

/** 引擎 general.id -> web/assets/generals 下的文件名 */
export const GENERAL_ART = {
  caocao: 'caocao.jpg',
  simayi: 'simayi.jpg',
  xiahoudun: 'xiahoudun.jpg',
  zhangliao: 'zhangliao.jpg',
  xuchu: 'xuchu.jpg',
  guojia: 'guojia.jpg',
  zhenji: 'zhenji.jpg',
  liubei: 'liubei.jpg',
  guanyu: 'guanyu.jpg',
  zhangfei: 'zhangfei.jpg',
  zhugeliang: 'zhugeliang.jpg',
  zhaoyun: 'zhaoyun.jpg',
  machao: 'machao.jpg',
  huangyueying: 'huangyueying.jpg',
  sunquan: 'sunquan.jpg',
  ganning: 'ganning.jpg',
  lvmeng: 'lvmeng.jpg',
  huanggai: 'huanggai.jpg',
  zhouyu: 'zhouyu.jpg',
  daqiao: 'daqiao.jpg',
  luxun: 'luxun.jpg',
  sunshangxiang: 'sunshangxiang.jpg',
  huatuo: 'huatuo.jpg',
  lvbu: 'lvbu.jpg',
  diaochan: 'diaochan.jpg',
  // ---- 风火林山 32 名扩展武将 ----
  xiahouyuan: 'xiahouyuan.jpg', caoren: 'caoren.jpg', huangzhong: 'huangzhong.jpg', weiyan: 'weiyan.jpg',
  xiaoqiao: 'xiaoqiao.jpg', zhoutai: 'zhoutai.jpg', zhangjiao: 'zhangjiao.jpg', yuji: 'yuji.jpg',
  dianwei: 'dianwei.jpg', xunyu: 'xunyu.jpg', wolong: 'wolong.jpg', pangtong: 'pangtong.jpg',
  taishici: 'taishici.jpg', pangde: 'pangde.jpg', yuanshao: 'yuanshao.jpg', yanliangwenchou: 'yanliangwenchou.jpg',
  xuhuang: 'xuhuang.jpg', caopi: 'caopi.jpg', menghuo: 'menghuo.jpg', zhurong: 'zhurong.jpg',
  sunjian: 'sunjian.jpg', lusu: 'lusu.jpg', dongzhuo: 'dongzhuo.jpg', jiaxu: 'jiaxu.jpg',
  zhanghe: 'zhanghe.jpg', dengai: 'dengai.jpg', jiangwei: 'jiangwei.jpg', liushan: 'liushan.jpg',
  sunce: 'sunce.jpg', zhangzhaozhanghong: 'zhangzhaozhanghong.jpg', zuoci: 'zuoci.jpg', caiwenji: 'caiwenji.jpg',
};

/** 牌名（typeName）-> 无名杀卡牌图 key（web/assets/cards/<key>.png） */
export const CARD_ART = {
  // 基本牌
  '杀': 'sha',
  // 火杀 / 雷杀：本地无名杀官方以 image/card/sha.png 为底图（同步脚本原字节复制为语义化文件名），
  // 官方通过 .card.fullskin.fire/.thunder 的牌名色与描边区分属性；前端按 nature 精确取图，不拿其他牌图顶包、不染色插画。
  '火杀': 'sha_fire',
  '雷杀': 'sha_thunder',
  '闪': 'shan',
  '桃': 'tao',
  '酒': 'jiu',
  // 锦囊牌
  '过河拆桥': 'guohe',
  '顺手牵羊': 'shunshou',
  '无中生有': 'wuzhong',
  '决斗': 'juedou',
  '南蛮入侵': 'nanman',
  '万箭齐发': 'wanjian',
  '桃园结义': 'taoyuan',
  '五谷丰登': 'wugu',
  '借刀杀人': 'jiedao',
  '无懈可击': 'wuxie',
  '乐不思蜀': 'lebu',
  '闪电': 'shandian',
  '火攻': 'huogong',
  '铁索连环': 'tiesuo',
  '兵粮寸断': 'bingliang',
  // 武器
  '诸葛连弩': 'zhuge',
  '雌雄双股剑': 'cixiong',
  '青釭剑': 'qinggang',
  '青龙偃月刀': 'qinglong',
  '丈八蛇矛': 'zhangba',
  '贯石斧': 'guanshi',
  '方天画戟': 'fangtian',
  '麒麟弓': 'qilin',
  '寒冰剑': 'hanbing',
  '古锭刀': 'guding',
  '朱雀羽扇': 'zhuque',
  // 防具
  '八卦阵': 'bagua',
  '仁王盾': 'renwang',
  '藤甲': 'tengjia',
  '白银狮子': 'baiyin',
  // +1 马
  '赤兔': 'chitu',
  '大宛': 'dawan',
  '紫骍': 'zixin',
  '骅骝': 'hualiu',
  // -1 马
  '的卢': 'dilu',
  '绝影': 'jueying',
  '爪黄飞电': 'zhuahuang',
};

/** 取得某武将的立绘 URL；无映射时返回空字符串（前端走暗金降级样式）。 */
export function generalArtUrl(generalId) {
  const file = GENERAL_ART[generalId];
  return file ? new URL(`generals/${file}`, ASSET_BASE).href : '';
}

/** 取得某张牌的插画 key（无映射返回空字符串）。 */
export function cardArtKey(nameOrCard) {
  const name = typeof nameOrCard === 'string'
    ? nameOrCard
    : (nameOrCard && (nameOrCard.typeName || nameOrCard.name)) || '';
  const nature = typeof nameOrCard === 'object' && nameOrCard ? nameOrCard.nature : '';
  if (nature === 'fire') return 'sha_fire';
  if (nature === 'thunder') return 'sha_thunder';
  return CARD_ART[name] || '';
}

/** 取得某张牌的插画 URL；无映射时返回空字符串（前端走暗金降级样式）。 */
export function cardArtUrl(nameOrCard) {
  const key = cardArtKey(nameOrCard);
  return key ? new URL(`cards/${key}.png`, ASSET_BASE).href : '';
}

/** 由引擎 general id 查找 meta 中的武将定义（用于立绘 id 与技能等）。 */
export function findGeneral(meta, generalId) {
  if (!meta || !Array.isArray(meta.generals)) return null;
  return meta.generals.find((g) => g && g.id === generalId) || null;
}
