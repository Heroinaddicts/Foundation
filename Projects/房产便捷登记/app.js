App({
  onLaunch() {
    const storageKey = 'housing-records'
    const records = wx.getStorageSync(storageKey)

    if (!Array.isArray(records)) {
      wx.setStorageSync(storageKey, [])
    }
  },
  globalData: {
    storageKey: 'housing-records'
  }
})
