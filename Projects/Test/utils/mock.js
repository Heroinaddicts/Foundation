const pageNavs = [
  {
    key: 'index',
    title: '会员首页',
    path: '/pages/index/index',
  },
  {
    key: 'mall',
    title: '积分商城',
    path: '/pages/mall/index',
  },
  {
    key: 'distribution',
    title: '分销中心',
    path: '/pages/distribution/index',
  },
  {
    key: 'merchant',
    title: '商家后台',
    path: '/pages/merchant/index',
  },
]

const homeData = {
  hero: {
    kicker: '365 充值积分会员原型',
    badge: '假数据演示',
    title: '充值 365 元，到账 365 积分',
    desc: '系统每天自动扣 1 积分，商城商品必须按现金 9 : 积分 1 组合支付，另带分销和商家后台演示。',
  },
  metrics: [
    { label: '当前积分', value: '318' },
    { label: '剩余天数', value: '318天' },
    { label: '设备权益', value: '1台' },
  ],
  memberCard: {
    name: '林女士',
    level: '年度设备会员',
    planName: '365 元设备会员包',
    price: '365元',
    points: '365积分',
    dailyDeduct: '每天自动扣 1 积分',
    deviceGift: '充值后可免费赠送便携护理设备 1 台',
    nextDeduct: '下次扣减时间：2026-03-26 00:30',
  },
  benefits: [
    { label: '累计到账积分', value: '365' },
    { label: '累计已扣减', value: '47' },
    { label: '设备发放状态', value: '待发货' },
    { label: '本月商城消费', value: '2笔' },
  ],
  rules: [
    '用户充值 365 元后，账户立即增加 365 积分。',
    '系统每天自动扣减 1 积分，不要求用户当天必须消费。',
    '商城下单必须现金和积分混合支付，默认按 9 : 1 比例抵扣。',
    '免费送设备属于充值权益，可由商家后台审核、发货、备注。',
  ],
  deductions: [
    {
      id: 'd1',
      title: '每日系统扣减',
      date: '2026-03-25 00:30',
      delta: '-1 积分',
      balance: '剩余 318 积分',
    },
    {
      id: 'd2',
      title: '每日系统扣减',
      date: '2026-03-24 00:30',
      delta: '-1 积分',
      balance: '剩余 319 积分',
    },
    {
      id: 'd3',
      title: '商城消费抵扣',
      date: '2026-03-22 15:16',
      delta: '-10 积分',
      balance: '购买轻养礼盒',
    },
  ],
}

const mallData = {
  hero: {
    kicker: '积分 + 现金组合支付',
    badge: '商城演示',
    title: '商城商品必须按 9 : 1 混合结算',
    desc: '以下都是假商品和假图，主要展示积分支付规则与商品展示形式。',
  },
  payRules: [
    { label: '支付公式', value: '现金 9 份 + 积分 1 份' },
    { label: '示例', value: '总价 100，需要支付 90 元 + 10 积分' },
    { label: '限制', value: '不能全积分支付，必须搭配现金' },
  ],
  categories: ['轻养礼盒', '设备耗材', '私护套组', '体验礼包'],
  products: [
    {
      id: 'p1',
      name: '轻养礼盒',
      desc: '入门体验款，适合新会员首单演示。',
      total: '总价值 100',
      cash: '90元',
      points: '10积分',
      stock: '库存 68',
      tag: '热卖',
      tagClass: 'status-hot',
      tone: 'tone-amber',
      coverText: '礼盒',
    },
    {
      id: 'p2',
      name: '便携护理头套组',
      desc: '搭配赠送设备的耗材类商品。',
      total: '总价值 200',
      cash: '180元',
      points: '20积分',
      stock: '库存 42',
      tag: '搭配购',
      tagClass: 'status-wait',
      tone: 'tone-blue',
      coverText: '耗材',
    },
    {
      id: 'p3',
      name: '胶原饮品月卡',
      desc: '按月发货的订阅式商品演示。',
      total: '总价值 300',
      cash: '270元',
      points: '30积分',
      stock: '库存 25',
      tag: '会员款',
      tagClass: 'status-done',
      tone: 'tone-green',
      coverText: '月卡',
    },
    {
      id: 'p4',
      name: '高阶护理尊享包',
      desc: '高客单商品，验证大额混合支付展示。',
      total: '总价值 500',
      cash: '450元',
      points: '50积分',
      stock: '库存 10',
      tag: '新品',
      tagClass: 'status-hot',
      tone: 'tone-red',
      coverText: '尊享',
    },
  ],
}

const distributionData = {
  hero: {
    kicker: '邀请有奖',
    badge: '分销演示',
    title: '分销中心展示邀请、团队和佣金',
    desc: '用于演示“推广会员充值 / 商城下单后返佣”的页面结构，数据全部为假数据。',
  },
  stats: [
    { label: '累计邀请', value: '28人' },
    { label: '待结算佣金', value: '￥486' },
    { label: '本月已结算', value: '￥1,268' },
    { label: '今日新增', value: '3人' },
  ],
  invite: {
    code: 'SUISUI365',
    poster: '海报功能可接后端生成',
  },
  steps: [
    '分享邀请码或海报给新用户。',
    '用户充值 365 元或在商城完成混合支付订单。',
    '系统根据规则生成佣金记录，商家后台可审核结算。',
  ],
  teamMembers: [
    {
      id: 'm1',
      name: '周女士',
      status: '已充值 365 元',
      joinedAt: '2026-03-12 加入',
      income: '+￥36.50',
    },
    {
      id: 'm2',
      name: '陈先生',
      status: '商城下单 2 笔',
      joinedAt: '2026-03-18 加入',
      income: '+￥58.00',
    },
    {
      id: 'm3',
      name: '刘女士',
      status: '待首充',
      joinedAt: '2026-03-24 加入',
      income: '+￥0.00',
    },
  ],
  commissions: [
    {
      id: 'c1',
      scene: '会员充值返佣',
      orderNo: 'FX20260325001',
      amount: '￥36.50',
      status: '待结算',
      statusClass: 'status-wait',
    },
    {
      id: 'c2',
      scene: '商城订单返佣',
      orderNo: 'FX20260322008',
      amount: '￥18.00',
      status: '已结算',
      statusClass: 'status-done',
    },
    {
      id: 'c3',
      scene: '商城订单返佣',
      orderNo: 'FX20260321005',
      amount: '￥40.00',
      status: '已结算',
      statusClass: 'status-done',
    },
  ],
}

const merchantData = {
  hero: {
    kicker: '商家管理台',
    badge: '后台演示',
    title: '查看会员充值、设备发放和积分扣减任务',
    desc: '这里演示商家版的首页结构，不接数据库，只展示关键业务模块。',
  },
  stats: [
    { label: '会员总数', value: '168' },
    { label: '今日充值', value: '6笔' },
    { label: '待发设备', value: '8台' },
    { label: '今晚待扣积分', value: '92人' },
  ],
  rechargeOrders: [
    {
      id: 'r1',
      member: '林女士',
      plan: '365 元设备会员包',
      amount: '￥365',
      points: '+365积分',
      time: '2026-03-25 10:22',
    },
    {
      id: 'r2',
      member: '周女士',
      plan: '365 元设备会员包',
      amount: '￥365',
      points: '+365积分',
      time: '2026-03-25 09:46',
    },
  ],
  pointTasks: [
    {
      id: 't1',
      member: '林女士',
      task: '每日扣减 1 积分',
      time: '2026-03-26 00:30',
      status: '待执行',
    },
    {
      id: 't2',
      member: '周女士',
      task: '每日扣减 1 积分',
      time: '2026-03-26 00:30',
      status: '待执行',
    },
    {
      id: 't3',
      member: '陈先生',
      task: '每日扣减 1 积分',
      time: '2026-03-26 00:30',
      status: '待执行',
    },
  ],
  deviceRecords: [
    {
      id: 'g1',
      member: '林女士',
      device: '便携护理仪',
      status: '待发货',
      statusClass: 'status-wait',
      remark: '已完成充值，等待仓库出库',
    },
    {
      id: 'g2',
      member: '周女士',
      device: '便携护理仪',
      status: '已发货',
      statusClass: 'status-done',
      remark: '顺丰单号：SF1234567890',
    },
  ],
  goodsSales: [
    {
      id: 's1',
      name: '轻养礼盒',
      payRule: '90元 + 10积分',
      volume: '今日 12 单',
    },
    {
      id: 's2',
      name: '胶原饮品月卡',
      payRule: '270元 + 30积分',
      volume: '今日 4 单',
    },
  ],
}

function clone(data) {
  return JSON.parse(JSON.stringify(data))
}

function getPageNavs(activeKey) {
  return pageNavs.map((item) => ({
    ...item,
    active: item.key === activeKey,
    navClass: item.key === activeKey ? 'nav-pill-active' : '',
  }))
}

module.exports = {
  clone,
  distributionData,
  getPageNavs,
  homeData,
  mallData,
  merchantData,
}
