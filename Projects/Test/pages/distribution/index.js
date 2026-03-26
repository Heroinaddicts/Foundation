const { clone, distributionData, getPageNavs } = require('../../utils/mock')

Page({
  data: {
    navs: getPageNavs('distribution'),
    hero: clone(distributionData.hero),
    stats: clone(distributionData.stats),
    invite: clone(distributionData.invite),
    steps: clone(distributionData.steps),
    teamMembers: clone(distributionData.teamMembers),
    commissions: clone(distributionData.commissions),
  },

  goPage(e) {
    const { path } = e.currentTarget.dataset

    if (!path || `/${this.route}` === path) {
      return
    }

    wx.redirectTo({ url: path })
  },

  copyInviteCode() {
    wx.setClipboardData({
      data: this.data.invite.code,
    })
  },

  previewPoster() {
    wx.showToast({
      title: '正式版可生成海报',
      icon: 'none',
    })
  },
})
