const { formatTime, normalizeText, buildAddressLabel, formatPrice } = require('../../utils/util')
const { readRecords, writeRecords } = require('../../utils/recordStore')

const PAGE_SIZE = 8

const createEmptySearch = () => ({
  keyword: ''
})

Page({
  data: {
    search: createEmptySearch(),
    records: [],
    filteredRecords: [],
    pagedRecords: [],
    recordCount: 0,
    filteredCount: 0,
    hasActiveSearch: false,
    pageNo: 1,
    pageSize: PAGE_SIZE,
    totalPages: 0,
    pageStart: 0,
    pageEnd: 0,
    hasPrevPage: false,
    hasNextPage: false,
    emptyStateTitle: '还没有房源信息',
    emptyStateDescription: '点击“新增信息”，先把第一套房源录进去。'
  },

  onShow() {
    this.refreshRecords()
  },

  refreshRecords() {
    const records = readRecords()
      .sort((left, right) => (right.updatedAt || 0) - (left.updatedAt || 0))
      .map(record => this.decorateRecord(record))

    this.setData({
      records,
      recordCount: records.length
    })

    this.applySearch({ records })
  },

  decorateRecord(record) {
    return {
      ...record,
      addressLabel: buildAddressLabel(record),
      updatedAtLabel: formatTime(new Date(record.updatedAt || Date.now())),
      priceLabel: formatPrice(record.price)
    }
  },

  buildKeywordTokens(keyword) {
    return `${keyword || ''}`
      .split(/\s+/)
      .map(normalizeText)
      .filter(Boolean)
  },

  buildSearchText(record) {
    return normalizeText([
      record.community,
      record.building,
      record.unit,
      record.room,
      record.property,
      record.price,
      record.landlordName,
      record.landlordPhone,
      record.lockCode,
      record.notes
    ].filter(Boolean).join(' '))
  },

  buildPageState(records, requestedPageNo) {
    const totalPages = records.length ? Math.ceil(records.length / PAGE_SIZE) : 0
    const safePageNo = totalPages ? Math.min(Math.max(requestedPageNo, 1), totalPages) : 1
    const startIndex = totalPages ? (safePageNo - 1) * PAGE_SIZE : 0
    const pagedRecords = records.slice(startIndex, startIndex + PAGE_SIZE)

    return {
      pagedRecords,
      pageNo: safePageNo,
      totalPages,
      pageStart: records.length ? startIndex + 1 : 0,
      pageEnd: startIndex + pagedRecords.length,
      hasPrevPage: safePageNo > 1,
      hasNextPage: totalPages > 0 && safePageNo < totalPages
    }
  },

  applySearch(options = {}) {
    const records = options.records || this.data.records
    const resetPage = !!options.resetPage
    const keyword = this.data.search.keyword
    const keywordTokens = this.buildKeywordTokens(keyword)

    const filteredRecords = records.filter(record => {
      const searchText = this.buildSearchText(record)
      return !keywordTokens.length || keywordTokens.every(token => searchText.includes(token))
    })

    const pageState = this.buildPageState(filteredRecords, resetPage ? 1 : this.data.pageNo)

    this.setData({
      filteredRecords,
      filteredCount: filteredRecords.length,
      hasActiveSearch: !!`${keyword || ''}`.trim(),
      ...pageState,
      emptyStateTitle: records.length ? '没有匹配的房源' : '还没有房源信息',
      emptyStateDescription: records.length
        ? '试试更短的关键词，或者清空查找后翻页浏览全部信息。'
        : '点击“新增信息”，先把第一套房源录进去。'
    })
  },

  setPage(pageNo) {
    const pageState = this.buildPageState(this.data.filteredRecords, pageNo)
    this.setData(pageState)
  },

  handleSearchInput(e) {
    const value = e.detail.value

    this.setData({
      'search.keyword': value
    }, () => {
      this.applySearch({ resetPage: true })
    })
  },

  resetSearch() {
    this.setData({
      search: createEmptySearch()
    }, () => {
      this.applySearch({ resetPage: true })
    })
  },

  goToCreatePage() {
    wx.navigateTo({
      url: '/pages/form/index'
    })
  },

  goToEditPage(e) {
    const { id } = e.currentTarget.dataset

    wx.navigateTo({
      url: `/pages/form/index?id=${id}`
    })
  },

  goPrevPage() {
    if (!this.data.hasPrevPage) {
      return
    }

    this.setPage(this.data.pageNo - 1)
  },

  goNextPage() {
    if (!this.data.hasNextPage) {
      return
    }

    this.setPage(this.data.pageNo + 1)
  },

  callLandlord(e) {
    const phoneNumber = `${e.currentTarget.dataset.phone || ''}`.trim()

    if (!phoneNumber) {
      wx.showToast({
        title: '未填写联系电话',
        icon: 'none'
      })
      return
    }

    wx.makePhoneCall({
      phoneNumber,
      fail: () => {
        wx.showToast({
          title: '拨号失败',
          icon: 'none'
        })
      }
    })
  },

  deleteRecord(e) {
    const { id, address } = e.currentTarget.dataset

    wx.showModal({
      title: '删除信息',
      content: `确定删除 ${address} 吗？`,
      confirmText: '删除',
      confirmColor: '#c64747',
      success: result => {
        if (!result.confirm) {
          return
        }

        const nextRecords = readRecords().filter(record => record.id !== id)
        writeRecords(nextRecords)
        this.refreshRecords()

        wx.showToast({
          title: '已删除',
          icon: 'success'
        })
      }
    })
  }
})
