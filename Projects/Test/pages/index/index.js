const { clone, getPageNavs, homeData } = require('../../utils/mock')

Page({
  data: {
    navs: getPageNavs('index'),
    hero: clone(homeData.hero),
    metrics: clone(homeData.metrics),
    memberCard: clone(homeData.memberCard),
    benefits: clone(homeData.benefits),
    rules: clone(homeData.rules),
    deductions: clone(homeData.deductions),
  },

  goPage(e) {
    const { path } = e.currentTarget.dataset

    if (!path || `/${this.route}` === path) {
      return
    }

    wx.redirectTo({ url: path })
  },

  showRechargeDemo() {
    wx.showModal({
      title: '充值演示说明',
      content:
        '当前是前端假数据原型。正式接入时可补微信支付、充值入账、积分到账、赠送设备审核和发货流程。',
      showCancel: false,
    })
  },

  showRuleIntro() {
    wx.showToast({
      title: '规则已展示在下方',
      icon: 'none',
    })
  },
})
