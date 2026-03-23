const formatTime = date => {
  const year = date.getFullYear()
  const month = date.getMonth() + 1
  const day = date.getDate()
  const hour = date.getHours()
  const minute = date.getMinutes()
  const second = date.getSeconds()

  return `${[year, month, day].map(formatNumber).join('/')} ${[hour, minute, second].map(formatNumber).join(':')}`
}

const formatNumber = n => {
  n = n.toString()
  return n[1] ? n : `0${n}`
}

const normalizeText = value => {
  const text = value === undefined || value === null ? '' : `${value}`
  return text.trim().replace(/\s+/g, '').toLowerCase()
}

const ensureSuffix = (value, suffix, existingSuffixes = []) => {
  const text = value === undefined || value === null ? '' : `${value}`.trim()

  if (!text) {
    return ''
  }

  if (existingSuffixes.some(item => text.endsWith(item))) {
    return text
  }

  return `${text}${suffix}`
}

const ensurePrefix = (value, prefix) => {
  const text = value === undefined || value === null ? '' : `${value}`.trim()

  if (!text) {
    return ''
  }

  if (text.startsWith(prefix)) {
    return text
  }

  return `${prefix}${text}`
}

const buildAddressLabel = record => {
  return [
    ensurePrefix(record.community, '小区'),
    ensureSuffix(record.building, '栋', ['栋', '幢', '座', '号楼']),
    ensureSuffix(record.unit, '单元', ['单元']),
    ensureSuffix(record.room, '室', ['室'])
  ]
    .filter(Boolean)
    .join(' ')
}

const formatPrice = value => {
  const text = value === undefined || value === null ? '' : `${value}`.trim()

  if (!text) {
    return '未填写'
  }

  if (/^\d+(\.\d+)?$/.test(text)) {
    return `¥${text}`
  }

  return text
}

module.exports = {
  formatTime,
  normalizeText,
  buildAddressLabel,
  formatPrice
}
