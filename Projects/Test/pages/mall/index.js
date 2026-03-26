const { clone, getPageNavs, mallData } = require('../../utils/mock')

Page({
  data: {
    navs: getPageNavs('mall'),
    hero: clone(mallData.hero),
    payRules: clone(mallData.payRules),
    categories: clone(mallData.categories),
    products: clone(mallData.products),
  },

  goPage(e) {
    const { path } = e.currentTarget.dataset

    if (!path || `/${this.route}` === path) {
      return
    }

    wx.redirectTo({ url: path })
  },

  previewOrder(e) {
    const { name, cash, points } = e.currentTarget.dataset

    wx.showModal({
      title: '模拟下单',
      content: `${name}\n演示支付方式：${cash} + ${points}\n当前版本只做前端展示。`,
      showCancel: false,
    })
  },
})
