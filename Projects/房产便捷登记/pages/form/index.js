const { buildAddressLabel } = require('../../utils/util')
const { readRecords, writeRecords, findRecordById, createAddressKey, prepareRecord } = require('../../utils/recordStore')

const createEmptyForm = () => ({
  id: '',
  community: '',
  building: '',
  unit: '',
  room: '',
  property: '',
  price: '',
  landlordName: '',
  landlordPhone: '',
  lockCode: '',
  notes: ''
})

Page({
  data: {
    form: createEmptyForm(),
    initialForm: createEmptyForm(),
    isEditing: false,
    hasFilledForm: false
  },

  onLoad(options) {
    if (options && options.id) {
      this.loadRecord(options.id)
      return
    }

    this.syncNavigationTitle(false)
  },

  syncNavigationTitle(isEditing) {
    wx.setNavigationBarTitle({
      title: isEditing ? '编辑记录' : '新增记录'
    })
  },

  loadRecord(id) {
    const record = findRecordById(id)

    if (!record) {
      wx.showToast({
        title: '记录不存在',
        icon: 'none'
      })

      setTimeout(() => {
        this.safeGoBack()
      }, 600)

      return
    }

    const form = {
      id: record.id,
      community: record.community,
      building: record.building,
      unit: record.unit,
      room: record.room,
      property: record.property,
      price: record.price,
      landlordName: record.landlordName || '',
      landlordPhone: record.landlordPhone || '',
      lockCode: record.lockCode,
      notes: record.notes || ''
    }

    this.setData({
      form,
      initialForm: {
        ...form
      },
      isEditing: true,
      hasFilledForm: true
    })

    this.syncNavigationTitle(true)
  },

  hasFilledForm(form) {
    return Object.keys(form).some(key => key !== 'id' && `${form[key] || ''}`.trim())
  },

  handleInput(e) {
    const { field } = e.currentTarget.dataset
    const value = e.detail.value
    const nextForm = {
      ...this.data.form,
      [field]: value
    }

    this.setData({
      [`form.${field}`]: value,
      hasFilledForm: this.hasFilledForm(nextForm)
    })
  },

  resetForm() {
    const restoredForm = {
      ...this.data.initialForm
    }

    this.setData({
      form: restoredForm,
      hasFilledForm: this.hasFilledForm(restoredForm)
    })
  },

  validateForm(form) {
    const requiredFields = [
      { key: 'community', label: '小区' },
      { key: 'building', label: '楼栋' },
      { key: 'unit', label: '单元' },
      { key: 'room', label: '门牌号' },
      { key: 'property', label: '房源' }
    ]

    const missingField = requiredFields.find(item => !`${form[item.key] || ''}`.trim())

    if (missingField) {
      wx.showToast({
        title: `请输入${missingField.label}`,
        icon: 'none'
      })
      return false
    }

    return true
  },

  submitRecord() {
    const form = {
      ...this.data.form
    }

    if (!this.validateForm(form)) {
      return
    }

    const records = readRecords()
    const addressKey = createAddressKey(form)
    const duplicateRecord = records.find(record => {
      const recordAddressKey = record.addressKey || createAddressKey(record)
      return recordAddressKey === addressKey && record.id !== form.id
    })

    if (duplicateRecord) {
      wx.showModal({
        title: '地址已存在',
        content: `${buildAddressLabel(duplicateRecord)} 已有记录，是否覆盖原内容？`,
        confirmText: '覆盖保存',
        confirmColor: '#1f6a54',
        success: result => {
          if (result.confirm) {
            this.persistRecord(duplicateRecord)
          }
        }
      })
      return
    }

    this.persistRecord()
  },

  persistRecord(overwriteRecord) {
    const form = {
      ...this.data.form
    }
    const currentRecords = readRecords()
    const wasEditing = this.data.isEditing || !!overwriteRecord
    let editingRecord = null
    let targetRecord = overwriteRecord || null

    const nextRecords = currentRecords.filter(record => {
      if (form.id && record.id === form.id) {
        editingRecord = record
        return false
      }

      if (overwriteRecord && record.id === overwriteRecord.id) {
        targetRecord = record
        return false
      }

      return true
    })

    const baseRecord = targetRecord || editingRecord
    const savedRecord = prepareRecord({
      ...form,
      id: overwriteRecord ? overwriteRecord.id : form.id,
      createdAt: baseRecord ? baseRecord.createdAt : form.createdAt
    }, baseRecord)

    nextRecords.unshift(savedRecord)
    writeRecords(nextRecords)

    wx.showToast({
      title: wasEditing ? '记录已更新' : '记录已保存',
      icon: 'success'
    })

    setTimeout(() => {
      this.safeGoBack()
    }, 500)
  },

  safeGoBack() {
    if (getCurrentPages().length > 1) {
      wx.navigateBack({
        delta: 1
      })
      return
    }

    wx.reLaunch({
      url: '/pages/index/index'
    })
  }
})
