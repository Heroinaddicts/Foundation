const { clone, getPageNavs, merchantData } = require('../../utils/mock')

Page({
  data: {
    navs: getPageNavs('merchant'),
    hero: clone(merchantData.hero),
    stats: clone(merchantData.stats),
    rechargeOrders: clone(merchantData.rechargeOrders),
    pointTasks: clone(merchantData.pointTasks),
    deviceRecords: clone(merchantData.deviceRecords),
    goodsSales: clone(merchantData.goodsSales),
  },

  goPage(e) {
    const { path } = e.currentTarget.dataset

    if (!path || `/${this.route}` === path) {
      return
    }

    wx.redirectTo({ url: path })
  },

  triggerTaskDemo() {
    wx.showToast({
      title: '正式版这里可执行任务',
      icon: 'none',
    })
  },

  exportDemo() {
    wx.showToast({
      title: '正式版可导出报表',
      icon: 'none',
    })
  },
})
