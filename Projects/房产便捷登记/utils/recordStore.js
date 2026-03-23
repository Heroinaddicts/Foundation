const { normalizeText } = require('./util')

const STORAGE_KEY = 'housing-records'

const readRecords = () => {
  const records = wx.getStorageSync(STORAGE_KEY)
  return Array.isArray(records) ? records : []
}

const writeRecords = records => {
  wx.setStorageSync(STORAGE_KEY, Array.isArray(records) ? records : [])
}

const findRecordById = id => {
  if (!id) {
    return null
  }

  return readRecords().find(record => record.id === id) || null
}

const sanitizeText = value => {
  return value === undefined || value === null ? '' : `${value}`.trim()
}

const createAddressKey = record => {
  return [record.community, record.building, record.unit, record.room]
    .map(normalizeText)
    .join('::')
}

const createId = () => {
  return `house_${Date.now()}_${Math.random().toString(16).slice(2, 8)}`
}

const prepareRecord = (draft, existingRecord) => {
  const now = Date.now()
  const community = sanitizeText(draft.community)
  const building = sanitizeText(draft.building)
  const unit = sanitizeText(draft.unit)
  const room = sanitizeText(draft.room)
  const property = sanitizeText(draft.property)
  const price = sanitizeText(draft.price)
  const landlordName = sanitizeText(draft.landlordName)
  const landlordPhone = sanitizeText(draft.landlordPhone)
  const lockCode = sanitizeText(draft.lockCode)
  const notes = sanitizeText(draft.notes)

  return {
    id: existingRecord && existingRecord.id ? existingRecord.id : sanitizeText(draft.id) || createId(),
    community,
    building,
    unit,
    room,
    property,
    price,
    landlordName,
    landlordPhone,
    lockCode,
    notes,
    addressKey: createAddressKey({ community, building, unit, room }),
    createdAt: existingRecord && existingRecord.createdAt ? existingRecord.createdAt : draft.createdAt || now,
    updatedAt: now
  }
}

module.exports = {
  STORAGE_KEY,
  readRecords,
  writeRecords,
  findRecordById,
  createAddressKey,
  prepareRecord
}
