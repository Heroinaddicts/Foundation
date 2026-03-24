class MonthSummary {
  label: string;
  focus: string;
  count: string;
  accent: string;

  constructor(label: string, focus: string, count: string, accent: string) {
    this.label = label;
    this.focus = focus;
    this.count = count;
    this.accent = accent;
  }
}

class CalendarDay {
  value: string;
  marker: string;
  muted: boolean;
  today: boolean;

  constructor(value: string, marker: string = '', muted: boolean = false, today: boolean = false) {
    this.value = value;
    this.marker = marker;
    this.muted = muted;
    this.today = today;
  }
}

class WeekDayPlan {
  label: string;
  date: string;
  primary: string;
  secondary: string;
  tertiary: string;
  accent: string;
  today: boolean;

  constructor(label: string, date: string, primary: string, secondary: string, tertiary: string, accent: string,
    today: boolean = false) {
    this.label = label;
    this.date = date;
    this.primary = primary;
    this.secondary = secondary;
    this.tertiary = tertiary;
    this.accent = accent;
    this.today = today;
  }
}

class DayBlock {
  time: string;
  title: string;
  detail: string;
  tone: string;

  constructor(time: string, title: string, detail: string, tone: string) {
    this.time = time;
    this.title = title;
    this.detail = detail;
    this.tone = tone;
  }
}

class NoteDraft {
  title: string;
  body: string;
  meta: string;
  tint: string;

  constructor(title: string, body: string, meta: string, tint: string) {
    this.title = title;
    this.body = body;
    this.meta = meta;
    this.tint = tint;
  }
}

class WidgetPreview {
  size: string;
  title: string;
  detail: string;
  accent: string;

  constructor(size: string, title: string, detail: string, accent: string) {
    this.size = size;
    this.title = title;
    this.detail = detail;
    this.accent = accent;
  }
}

@Entry
@Component
struct Index {
  @State currentScreen: string = '日';
  @State selectedTool: string = '钢笔';
  @State selectedMonth: string = '03月';
  @State selectedDate: string = '23';
  @State layoutMode: string = 'phone';

  private screens: Array<string> = ['年', '月', '周', '日', '便签'];
  private weekHeaders: Array<string> = ['一', '二', '三', '四', '五', '六', '日'];
  private tools: Array<string> = ['钢笔', '荧光笔', '橡皮擦', '撤销'];
  private stamps: Array<string> = ['深度工作', '例会', '回电', '星标', '便利贴'];

  private yearRows: Array<Array<MonthSummary>> = [
    [
      new MonthSummary('01月', '寒假整理', '12 条安排', '#E0B763'),
      new MonthSummary('02月', '考试周', '8 条安排', '#D98D68'),
      new MonthSummary('03月', '方案冲刺', '17 条安排', '#2C5A4A')
    ],
    [
      new MonthSummary('04月', '出差计划', '9 条安排', '#6A8D7C'),
      new MonthSummary('05月', '项目验收', '14 条安排', '#8D6AA0'),
      new MonthSummary('06月', '旅行记录', '6 条安排', '#C17B4D')
    ],
    [
      new MonthSummary('07月', '暑期主题', '11 条安排', '#E0B763'),
      new MonthSummary('08月', '平板手写', '7 条安排', '#6A8D7C'),
      new MonthSummary('09月', '开学模式', '15 条安排', '#D98D68')
    ],
    [
      new MonthSummary('10月', '国庆出行', '5 条安排', '#C17B4D'),
      new MonthSummary('11月', '年度复盘', '10 条安排', '#8D6AA0'),
      new MonthSummary('12月', '明年规划', '13 条安排', '#2C5A4A')
    ]
  ];

  private monthRows: Array<Array<CalendarDay>> = [
    [
      new CalendarDay('24', '', true),
      new CalendarDay('25', '', true),
      new CalendarDay('26', '', true),
      new CalendarDay('27', '', true),
      new CalendarDay('28', '', true),
      new CalendarDay('1', '印'),
      new CalendarDay('2')
    ],
    [
      new CalendarDay('3'),
      new CalendarDay('4', '记'),
      new CalendarDay('5'),
      new CalendarDay('6', '贴'),
      new CalendarDay('7'),
      new CalendarDay('8'),
      new CalendarDay('9')
    ],
    [
      new CalendarDay('10'),
      new CalendarDay('11'),
      new CalendarDay('12', '印'),
      new CalendarDay('13'),
      new CalendarDay('14'),
      new CalendarDay('15'),
      new CalendarDay('16')
    ],
    [
      new CalendarDay('17'),
      new CalendarDay('18'),
      new CalendarDay('19'),
      new CalendarDay('20', '贴'),
      new CalendarDay('21'),
      new CalendarDay('22'),
      new CalendarDay('23', '今', false, true)
    ],
    [
      new CalendarDay('24'),
      new CalendarDay('25'),
      new CalendarDay('26', '印'),
      new CalendarDay('27'),
      new CalendarDay('28'),
      new CalendarDay('29'),
      new CalendarDay('30')
    ]
  ];

  private weekPlans: Array<WeekDayPlan> = [
    new WeekDayPlan('周一', '03/23', '09:00 晨间梳理', '14:00 方案草图', '20:00 复盘便签', '#2C5A4A', true),
    new WeekDayPlan('周二', '03/24', '10:30 客户回访', '16:00 手写纪要', '19:30 图片贴纸', '#8D6AA0'),
    new WeekDayPlan('周三', '03/25', '08:30 周会', '13:30 荧光标重点', '18:30 家庭安排', '#D98D68'),
    new WeekDayPlan('周四', '03/26', '09:30 深度工作', '15:00 Outlook 同步', '21:00 夜间备份', '#6A8D7C'),
    new WeekDayPlan('周五', '03/27', '11:00 对账', '14:30 周报手写', '17:30 印章整理', '#C17B4D'),
    new WeekDayPlan('周六', '03/28', '10:00 生活杂务', '15:00 周计划补写', '20:30 桌面卡片', '#E0B763'),
    new WeekDayPlan('周日', '03/29', '09:00 休息', '16:00 下周排程', '19:00 月视图整理', '#A36B6B')
  ];

  private dayBlocks: Array<DayBlock> = [
    new DayBlock('08:30', '晨间梳理', '左侧看时间，右侧直接写待办和批注。', '#EAD7B5'),
    new DayBlock('10:00', '产品例会', '支持钢笔 / 荧光笔切换，会议要点直接落在时间块旁。', '#D9E8DF'),
    new DayBlock('14:00', '深度设计', '放大后笔迹仍保持矢量感，不要出现涂抹糊边。', '#F0DFCC'),
    new DayBlock('19:30', '晚间复盘', '把印章、便利贴、本地图片都收回到夜间总结区。', '#E6DDF2')
  ];

  private notes: Array<NoteDraft> = [
    new NoteDraft('便利贴 A', '周四下午给客户回电话，放到桌面小组件顶部。', '固定到桌面', '#F7DFA8'),
    new NoteDraft('便利贴 B', '在平板上插入本地图片，作为行程封面草稿。', '本地图片入口', '#F2CAB6'),
    new NoteDraft('便利贴 C', '折叠屏展开态使用双栏，左边时间表，右边手写纸。', '折叠屏布局', '#D7E8D5')
  ];

  private widgets: Array<WidgetPreview> = [
    new WidgetPreview('小尺寸', '今日便利贴', '展示一张固定便签，点击直达对应日程。', '#2C5A4A'),
    new WidgetPreview('中尺寸', '今日日程 + 便签', '上半区显示时间轴摘要，下半区显示固定贴纸。', '#8D6AA0')
  ];

  private isWide(): boolean {
    return this.layoutMode !== 'phone';
  }

  private isTablet(): boolean {
    return this.layoutMode === 'tablet';
  }

  private layoutLabel(): string {
    if (this.layoutMode === 'tablet') {
      return '平板 / 展开态';
    }
    if (this.layoutMode === 'fold') {
      return '折叠屏';
    }
    return '手机';
  }

  @Builder
  private Tag(label: string, background: string, foreground: string) {
    Text(label)
      .fontSize(11)
      .fontColor(foreground)
      .padding({ left: 12, right: 12, top: 7, bottom: 7 })
      .backgroundColor(background)
      .borderRadius(16)
  }

  @Builder
  private TabChip(label: string) {
    Column({ space: 2 }) {
      Text(label)
        .fontSize(14)
        .fontWeight(this.currentScreen === label ? FontWeight.Bold : FontWeight.Medium)
        .fontColor(this.currentScreen === label ? '#1E312A' : '#F7F1E4')
      Text(this.currentScreen === label ? '设计中' : '预览')
        .fontSize(10)
        .fontColor(this.currentScreen === label ? '#657266' : '#D1DDD6')
    }
    .width(56)
    .padding({ top: 10, bottom: 10 })
    .backgroundColor(this.currentScreen === label ? '#FBF6EA' : '#2F4D42')
    .borderRadius(18)
    .onClick(() => {
      this.currentScreen = label;
    })
  }

  @Builder
  private ToolChip(label: string) {
    Text(label)
      .fontSize(12)
      .fontColor(this.selectedTool === label ? '#1E312A' : '#7B6E61')
      .padding({ left: 12, right: 12, top: 8, bottom: 8 })
      .backgroundColor(this.selectedTool === label ? '#F0DFC8' : '#FFF8EC')
      .borderRadius(16)
      .border({ width: 1, color: this.selectedTool === label ? '#7D5B2D' : '#E7DAC9' })
      .onClick(() => {
        this.selectedTool = label;
      })
  }

  @Builder
  private TopBar() {
    Column({ space: 18 }) {
      if (this.layoutMode === 'phone') {
        Column({ space: 12 }) {
          Column({ space: 6 }) {
            Text('鸿墨日程')
              .fontSize(32)
              .fontWeight(FontWeight.Bold)
              .fontColor('#1F2F2A')
            Text('只围绕需求做 UI：手写、四视图、Outlook 同步、本地备份、便签小组件。')
              .fontSize(14)
              .lineHeight(21)
              .fontColor('#7A6C60')
          }
          Row({ space: 8 }) {
            this.Tag(this.layoutLabel(), '#E7EFE9', '#2C5A4A')
            this.Tag('Outlook / 本地备份', '#F1E7D8', '#8B5B28')
          }
        }
        .width('100%')
      } else {
        Row() {
          Column({ space: 6 }) {
            Text('鸿墨日程')
              .fontSize(32)
              .fontWeight(FontWeight.Bold)
              .fontColor('#1F2F2A')
            Text('只围绕需求做 UI：手写、四视图、Outlook 同步、本地备份、便签小组件。')
              .fontSize(14)
              .lineHeight(21)
              .fontColor('#7A6C60')
          }
          Blank()
          Column({ space: 10 }) {
            this.Tag(this.layoutLabel(), '#E7EFE9', '#2C5A4A')
            this.Tag('Outlook / 本地备份', '#F1E7D8', '#8B5B28')
          }
          .alignItems(HorizontalAlign.End)
        }
        .width('100%')
        .alignItems(VerticalAlign.Top)
      }

      Column({ space: 12 }) {
        Row({ space: 8 }) {
          ForEach(this.screens, (screen: string) => {
            this.TabChip(screen)
          }, (screen: string) => screen)
        }

        if (this.layoutMode === 'phone') {
          Column({ space: 8 }) {
            Row({ space: 8 }) {
              this.Tag('手写区直写', '#E7EFE9', '#2C5A4A')
              this.Tag('四视图切换', '#F7EFD8', '#8B6520')
            }
            Row({ space: 8 }) {
              this.Tag('便签固定到小组件', '#F2E1DD', '#9B5E4D')
            }
          }
        } else {
          Row({ space: 8 }) {
            this.Tag('手写区直接输入', '#E7EFE9', '#2C5A4A')
            this.Tag('年/月/周/日切换', '#F7EFD8', '#8B6520')
            this.Tag('便利贴固定到小组件', '#F2E1DD', '#9B5E4D')
          }
        }
      }
      .width('100%')
    }
    .width('100%')
  }

  @Builder
  private ScreenTitle(title: string, subtitle: string, badge: string) {
    if (this.layoutMode === 'phone') {
      Column({ space: 10 }) {
        Column({ space: 5 }) {
          Text(title)
            .fontSize(24)
            .fontWeight(FontWeight.Bold)
            .fontColor('#1E3028')
          Text(subtitle)
            .fontSize(13)
            .lineHeight(19)
            .fontColor('#7E7062')
        }
        this.Tag(badge, '#E6EFE8', '#2C5A4A')
      }
      .width('100%')
      .alignItems(HorizontalAlign.Start)
    } else {
      Row() {
        Column({ space: 5 }) {
          Text(title)
            .fontSize(24)
            .fontWeight(FontWeight.Bold)
            .fontColor('#1E3028')
          Text(subtitle)
            .fontSize(13)
            .lineHeight(19)
            .fontColor('#7E7062')
        }
        Blank()
        this.Tag(badge, '#E6EFE8', '#2C5A4A')
      }
      .width('100%')
      .alignItems(VerticalAlign.Top)
    }
  }

  @Builder
  private DockAction(label: string, active: boolean) {
    Text(label)
      .layoutWeight(1)
      .fontSize(12)
      .textAlign(TextAlign.Center)
      .fontWeight(active ? FontWeight.Medium : FontWeight.Normal)
      .fontColor(active ? '#1F312A' : '#7A6D60')
      .padding({ top: 10, bottom: 10 })
      .backgroundColor(active ? '#EFE1C8' : '#00000000')
      .borderRadius(14)
      .onClick(() => {
        if (label === '钢笔') {
          this.selectedTool = '钢笔';
        } else if (label === '荧光') {
          this.selectedTool = '荧光笔';
        } else if (label === '橡皮') {
          this.selectedTool = '橡皮擦';
        } else if (label === '便签') {
          this.currentScreen = '便签';
        } else {
          this.selectedTool = '撤销';
        }
      })
  }

  @Builder
  private PaperToolDock() {
    Row({ space: 6 }) {
      this.DockAction('钢笔', this.selectedTool === '钢笔')
      this.DockAction('荧光', this.selectedTool === '荧光笔')
      this.DockAction('橡皮', this.selectedTool === '橡皮擦')
      this.DockAction('便签', false)
      this.DockAction('撤销', this.selectedTool === '撤销')
    }
    .width('100%')
    .padding(8)
    .backgroundColor('#F7F1E6')
    .borderRadius(20)
  }

  @Builder
  private TrackerMetricRow(label: string, value: string, tint: string) {
    Row() {
      Text(label)
        .fontSize(10)
        .fontColor('#625547')
      Blank()
      Text(value)
        .fontSize(10)
        .fontColor(tint)
    }
    .width('100%')
    .padding({ top: 5, bottom: 5 })
  }

  @Builder
  private MonthTrackerRail() {
    Column({ space: 8 }) {
      Text('2月')
        .fontSize(20)
        .fontWeight(FontWeight.Bold)
        .fontColor('#343028')

      Column({ space: 2 }) {
        Text('CALLIGRAPHY')
          .fontSize(10)
          .fontColor('#6E6256')
        this.TrackerMetricRow('WORK', '20.5', '#B04C52')
        this.TrackerMetricRow('READING', '52', '#8A5B28')
        this.TrackerMetricRow('SLEEP', '8h', '#6A8D7C')
      }
      .width('100%')
      .padding(10)
      .backgroundColor('#FBF8F1')
      .borderRadius(16)

      Column({ space: 4 }) {
        this.TrackerMetricRow('Mon', '■ ■ ■', '#C6B08C')
        this.TrackerMetricRow('Tue', '■ ■', '#C6B08C')
        this.TrackerMetricRow('Wed', '■ ■ ■', '#C6B08C')
        this.TrackerMetricRow('Thu', '■', '#C6B08C')
        this.TrackerMetricRow('Fri', '■ ■', '#C6B08C')
        this.TrackerMetricRow('Sat', '■', '#C6B08C')
        this.TrackerMetricRow('Sun', '■ ■', '#C6B08C')
      }
      .width('100%')
      .padding(10)
      .backgroundColor('#FBF8F1')
      .borderRadius(16)
    }
    .width(92)
    .padding(10)
    .backgroundColor('#F5EFE4')
    .borderRadius(18)
  }

  @Builder
  private MonthCard(month: MonthSummary) {
    Column({ space: 10 }) {
      Row() {
        Text(month.label)
          .fontSize(18)
          .fontWeight(FontWeight.Bold)
          .fontColor('#23352E')
        Blank()
        Text(month.count)
          .fontSize(11)
          .fontColor(month.accent)
      }
      .width('100%')

      Text(month.focus)
        .fontSize(13)
        .fontColor('#6F6459')

      Text(this.layoutMode === 'phone' ? '点击查看月视图' : '点击进入月视图并继续看当天手写页')
        .fontSize(11)
        .lineHeight(17)
        .fontColor('#847666')
    }
    .width('100%')
    .padding(16)
    .backgroundColor(this.selectedMonth === month.label ? '#FFF4D9' : '#FFF9EF')
    .borderRadius(24)
    .border({ width: 1, color: this.selectedMonth === month.label ? month.accent : '#E8DECF' })
    .onClick(() => {
      this.selectedMonth = month.label;
      this.currentScreen = '月';
    })
  }

  @Builder
  private YearScene() {
    Column({ space: 16 }) {
      this.ScreenTitle('年视图总览', '先看一整年的节奏分布，再点月份进入月视图。', '点击月份进入月视图')

      if (this.isTablet()) {
        Row({ space: 16 }) {
          Column({ space: 12 }) {
            ForEach(this.yearRows, (row: Array<MonthSummary>) => {
              Row({ space: 12 }) {
                ForEach(row, (month: MonthSummary) => {
                  Column() {
                    this.MonthCard(month)
                  }
                  .layoutWeight(1)
                }, (month: MonthSummary) => month.label)
              }
              .width('100%')
            })
          }
          .layoutWeight(7)

          Column({ space: 12 }) {
            Column({ space: 10 }) {
              Text('年度侧栏')
                .fontSize(18)
                .fontWeight(FontWeight.Bold)
                .fontColor('#23352E')
              Text('这里只保留需求相关信息：同步、备份、当前月份与设备布局提示。')
                .fontSize(12)
                .lineHeight(18)
                .fontColor('#7E7062')
              this.Tag('当前月份 ' + this.selectedMonth, '#E7EFE9', '#2C5A4A')
              this.Tag('本地备份开启', '#F7EFD8', '#8B6520')
              this.Tag('兼容手机 / 折叠屏 / 平板', '#F2E1DD', '#9B5E4D')
            }
            .width('100%')
            .padding(18)
            .backgroundColor('#FFF9EF')
            .borderRadius(28)

            Column({ space: 8 }) {
              Text('设计重点')
                .fontSize(16)
                .fontWeight(FontWeight.Medium)
                .fontColor('#23352E')
              Text('年视图不做重手写，只做快速跳转和年度密度感。')
                .fontSize(13)
                .lineHeight(20)
                .fontColor('#6F6459')
            }
            .width('100%')
            .padding(18)
            .backgroundColor('#EDE4D4')
            .borderRadius(24)
          }
          .layoutWeight(4)
        }
        .width('100%')
        .alignItems(VerticalAlign.Top)
      } else {
        Column({ space: 12 }) {
          ForEach(this.yearRows, (row: Array<MonthSummary>) => {
            Row({ space: 12 }) {
              ForEach(row, (month: MonthSummary) => {
                Column() {
                  this.MonthCard(month)
                }
                .layoutWeight(1)
              }, (month: MonthSummary) => month.label)
            }
            .width('100%')
          })

          Column({ space: 8 }) {
            Text('设计重点')
              .fontSize(16)
              .fontWeight(FontWeight.Medium)
              .fontColor('#23352E')
            Text('手机上用紧凑月卡片，折叠屏和平板再放大为分栏式年总览。')
              .fontSize(13)
              .lineHeight(20)
              .fontColor('#6F6459')
          }
          .width('100%')
          .padding(16)
          .backgroundColor('#EDE4D4')
          .borderRadius(24)
        }
        .width('100%')
      }
    }
    .width('100%')
    .padding(20)
    .backgroundColor('#FBF7EF')
    .borderRadius(32)
  }

  @Builder
  private CalendarCellView(day: CalendarDay) {
    Column({ space: 10 }) {
      Row() {
        Text(day.value)
          .fontSize(12)
          .fontWeight(day.today || this.selectedDate === day.value ? FontWeight.Bold : FontWeight.Normal)
          .fontColor(day.muted ? '#B8AB9C' : '#4A4036')
        Blank()
        if (day.marker !== '') {
          Text(day.marker)
            .fontSize(9)
            .fontColor(day.today ? '#8A5F24' : '#AA6A42')
            .padding({ left: 6, right: 6, top: 3, bottom: 3 })
            .backgroundColor(day.today ? '#F0E3B8' : '#F7EEE4')
            .borderRadius(8)
        }
      }
      .width('100%')

      if (day.today || this.selectedDate === day.value) {
        Row() {
          Text('手写')
            .fontSize(10)
            .fontColor('#5B5348')
            .padding({ left: 8, right: 8, top: 4, bottom: 4 })
            .backgroundColor('#F4E8CD')
            .borderRadius(8)
        }
        .width('100%')
      } else {
        Blank()
      }
    }
    .layoutWeight(1)
    .height(this.layoutMode === 'phone' ? 64 : 74)
    .padding({ left: 8, right: 8, top: 8, bottom: 8 })
    .alignItems(HorizontalAlign.Start)
    .backgroundColor(day.today || this.selectedDate === day.value ? '#FFF9E8' : '#FFFFFF')
    .border({ width: 1, color: day.muted ? '#F0E8DD' : '#E9DFD1' })
    .onClick(() => {
      if (!day.muted) {
        this.selectedDate = day.value;
      }
    })
  }

  @Builder
  private SelectedDayCard() {
    Column({ space: 10 }) {
      Row() {
        Text(this.selectedMonth + ' ' + this.selectedDate + ' 日')
          .fontSize(18)
          .fontWeight(FontWeight.Bold)
          .fontColor('#23352E')
        Blank()
        this.Tag('点击进入日视图', '#E7EFE9', '#2C5A4A')
      }
      .width('100%')

      Text('月视图主要负责筛选和跳转，不承载重手写。当天详情会在日视图继续展开。')
        .fontSize(13)
        .lineHeight(20)
        .fontColor('#6F6459')

      Row({ space: 8 }) {
        this.Tag('会议', '#E7EFE9', '#2C5A4A')
        this.Tag('便签 2', '#F2E1DD', '#9B5E4D')
        this.Tag('印章 1', '#F7EFD8', '#8B6520')
      }
    }
    .width('100%')
    .padding(18)
    .backgroundColor('#FFF9EF')
    .borderRadius(24)
    .onClick(() => {
      this.currentScreen = '日';
    })
  }

  @Builder
  private MonthScene() {
    Column({ space: 16 }) {
      this.ScreenTitle('月计划页面', '像纸质月计划一样，把手写、印章和便签直接落在日期格上。', this.selectedMonth + ' 已选')

      if (this.isWide()) {
        Row({ space: 12 }) {
          this.MonthTrackerRail()
          Column({ space: 12 }) {
            Row() {
              Text(this.selectedMonth)
                .fontSize(26)
                .fontWeight(FontWeight.Bold)
                .fontColor('#2E2A22')
              Blank()
              this.Tag('月 -> 日跳转', '#F7EFD8', '#8B6520')
            }
            .width('100%')

            Row() {
              ForEach(this.weekHeaders, (header: string) => {
                Text(header)
                  .fontSize(11)
                  .textAlign(TextAlign.Center)
                  .fontColor('#B0A08F')
                  .layoutWeight(1)
              }, (header: string) => header)
            }
            .width('100%')

            Column({ space: 0 }) {
              ForEach(this.monthRows, (row: Array<CalendarDay>) => {
                Row({ space: 0 }) {
                  ForEach(row, (day: CalendarDay) => {
                    this.CalendarCellView(day)
                  }, (day: CalendarDay) => day.value + day.marker)
                }
                .width('100%')
              })
            }
            .width('100%')
          }
          .layoutWeight(1)
        }
        .width('100%')
        .alignItems(VerticalAlign.Top)
      } else {
        Column({ space: 12 }) {
          Row() {
            Text(this.selectedMonth)
              .fontSize(24)
              .fontWeight(FontWeight.Bold)
              .fontColor('#2E2A22')
            Blank()
            this.Tag('月 -> 日', '#F7EFD8', '#8B6520')
          }
          .width('100%')

          Row({ space: 8 }) {
            this.Tag('手写直写', '#E7EFE9', '#2C5A4A')
            this.Tag('便签可固定', '#F2E1DD', '#9B5E4D')
          }

          Row() {
            ForEach(this.weekHeaders, (header: string) => {
              Text(header)
                .fontSize(11)
                .textAlign(TextAlign.Center)
                .fontColor('#B0A08F')
                .layoutWeight(1)
            }, (header: string) => header)
          }
          .width('100%')

          Column({ space: 0 }) {
            ForEach(this.monthRows, (row: Array<CalendarDay>) => {
              Row({ space: 0 }) {
                ForEach(row, (day: CalendarDay) => {
                  this.CalendarCellView(day)
                }, (day: CalendarDay) => day.value + day.marker)
              }
              .width('100%')
            })
          }
          .width('100%')
        }
        .width('100%')
      }
      this.PaperToolDock()
      this.SelectedDayCard()
    }
    .width('100%')
    .padding(20)
    .backgroundColor('#FFFFFF')
    .borderRadius(32)
  }

  @Builder
  private WeekPlanCard(plan: WeekDayPlan) {
    Column({ space: 10 }) {
      Row() {
        Column({ space: 2 }) {
          Text(plan.label)
            .fontSize(16)
            .fontWeight(FontWeight.Bold)
            .fontColor('#23352E')
          Text(plan.date)
            .fontSize(11)
            .fontColor('#8B7D6F')
        }
        Blank()
        if (plan.today) {
          this.Tag('今日', '#E7EFE9', '#2C5A4A')
        } else {
          this.Tag('周视图', '#F7EFD8', '#8B6520')
        }
      }
      .width('100%')

      Column({ space: 8 }) {
        Text(plan.primary)
          .fontSize(12)
          .fontColor('#23352E')
          .padding(10)
          .width('100%')
          .backgroundColor('#FFF9EF')
          .borderRadius(16)

        Text(plan.secondary)
          .fontSize(12)
          .fontColor('#23352E')
          .padding(10)
          .width('100%')
          .backgroundColor('#FFF9EF')
          .borderRadius(16)

        Text(plan.tertiary)
          .fontSize(12)
          .fontColor('#23352E')
          .padding(10)
          .width('100%')
          .backgroundColor('#FFF9EF')
          .borderRadius(16)
      }
      .width('100%')
    }
    .width('100%')
    .padding(16)
    .backgroundColor(plan.today ? '#F3E6CE' : '#F0E8DA')
    .borderRadius(24)
    .border({ width: 1, color: plan.accent })
  }

  @Builder
  private WeekScene() {
    Column({ space: 16 }) {
      this.ScreenTitle('周视图', '一周排程看整体节奏，手机是卡片流，平板是分栏周板。', '03/23 - 03/29')

      if (this.isTablet()) {
        Row({ space: 12 }) {
          ForEach(this.weekPlans, (plan: WeekDayPlan) => {
            Column() {
              this.WeekPlanCard(plan)
            }
            .layoutWeight(1)
          }, (plan: WeekDayPlan) => plan.label)
        }
        .width('100%')
        .alignItems(VerticalAlign.Top)
      } else {
        Column({ space: 12 }) {
          ForEach(this.weekPlans, (plan: WeekDayPlan) => {
            this.WeekPlanCard(plan)
          }, (plan: WeekDayPlan) => plan.label)
        }
        .width('100%')
      }

      Column({ space: 8 }) {
        Text('设计重点')
          .fontSize(16)
          .fontWeight(FontWeight.Medium)
          .fontColor('#23352E')
        Text('周视图只保留轻量手写摘要和时间块，不把它做成完整大画布，避免手机上太拥挤。')
          .fontSize(13)
          .lineHeight(20)
          .fontColor('#6F6459')
      }
      .width('100%')
      .padding(16)
      .backgroundColor('#EDE4D4')
      .borderRadius(24)
    }
    .width('100%')
    .padding(20)
    .backgroundColor('#FBF7EF')
    .borderRadius(32)
  }

  @Builder
  private DayBlockCard(block: DayBlock) {
    Row({ space: 12 }) {
      Column({ space: 4 }) {
        Text(block.time)
          .fontSize(14)
          .fontWeight(FontWeight.Bold)
          .fontColor('#2C5A4A')
        Text('时间块')
          .fontSize(11)
          .fontColor('#968878')
      }
      .width(56)
      .alignItems(HorizontalAlign.Start)

      Column({ space: 8 }) {
        Text(block.title)
          .fontSize(16)
          .fontWeight(FontWeight.Medium)
          .fontColor('#22342D')
        Text(block.detail)
          .fontSize(13)
          .lineHeight(20)
          .fontColor('#6F6459')
      }
      .layoutWeight(1)
      .padding(14)
      .backgroundColor(block.tone)
      .borderRadius(22)
    }
    .width('100%')
    .alignItems(VerticalAlign.Top)
  }

  @Builder
  private HandwritingBoard() {
    Column({ space: 12 }) {
      Row() {
        Text('手写纸面')
          .fontSize(18)
          .fontWeight(FontWeight.Bold)
          .fontColor('#23352E')
        Blank()
        this.Tag(this.selectedTool + ' 已选', '#E7EFE9', '#2C5A4A')
      }
      .width('100%')

      Column({ space: 10 }) {
        Row({ space: 10 }) {
          Text('09:00')
            .fontSize(12)
            .fontColor('#8E7F70')
          Text('项目例会纪要')
            .fontSize(13)
            .fontWeight(FontWeight.Medium)
            .fontColor('#2B3A34')
        }
        Row({ space: 10 }) {
          Text('  ·')
            .fontSize(12)
            .fontColor('#8E7F70')
          Text('手写重点一：同步 Outlook 会议后仍可继续批注。')
            .fontSize(13)
            .fontColor('#5F554A')
        }
        Row({ space: 10 }) {
          Text('  ·')
            .fontSize(12)
            .fontColor('#8E7F70')
          Text('手写重点二：放大后笔迹要清晰，荧光笔不糊边。')
            .fontSize(13)
            .fontColor('#5F554A')
        }
        Row({ space: 10 }) {
          Text('14:00')
            .fontSize(12)
            .fontColor('#8E7F70')
          Text('空白纸面预留给草图和简单图形。')
            .fontSize(13)
            .fontColor('#5F554A')
        }
      }
      .width('100%')
      .padding(18)
      .backgroundColor('#FFFDF7')
      .borderRadius(24)
      .border({ width: 1, color: '#E3D7C7' })

      if (this.layoutMode === 'phone') {
        Column({ space: 8 }) {
          Row({ space: 8 }) {
            Text(this.stamps[0])
              .fontSize(12)
              .fontColor('#704B1E')
              .padding({ left: 10, right: 10, top: 7, bottom: 7 })
              .backgroundColor('#F4E4BE')
              .borderRadius(14)
            Text(this.stamps[1])
              .fontSize(12)
              .fontColor('#704B1E')
              .padding({ left: 10, right: 10, top: 7, bottom: 7 })
              .backgroundColor('#F4E4BE')
              .borderRadius(14)
            Text(this.stamps[2])
              .fontSize(12)
              .fontColor('#704B1E')
              .padding({ left: 10, right: 10, top: 7, bottom: 7 })
              .backgroundColor('#F4E4BE')
              .borderRadius(14)
          }
          Row({ space: 8 }) {
            Text(this.stamps[3])
              .fontSize(12)
              .fontColor('#704B1E')
              .padding({ left: 10, right: 10, top: 7, bottom: 7 })
              .backgroundColor('#F4E4BE')
              .borderRadius(14)
            Text(this.stamps[4])
              .fontSize(12)
              .fontColor('#704B1E')
              .padding({ left: 10, right: 10, top: 7, bottom: 7 })
              .backgroundColor('#F4E4BE')
              .borderRadius(14)
          }
        }
        .width('100%')
      } else {
        Row({ space: 8 }) {
          ForEach(this.stamps, (stamp: string) => {
            Text(stamp)
              .fontSize(12)
              .fontColor('#704B1E')
              .padding({ left: 10, right: 10, top: 7, bottom: 7 })
              .backgroundColor('#F4E4BE')
              .borderRadius(14)
          }, (stamp: string) => stamp)
        }
        .width('100%')
      }
    }
    .width('100%')
    .padding(18)
    .backgroundColor('#F7F0E3')
    .borderRadius(28)
  }

  @Builder
  private DayScene() {
    Column({ space: 16 }) {
      this.ScreenTitle('日视图手写页', '这是核心界面：时间轴 + 手写区 + 工具条 + 印章 / 便签入口。', '核心主界面')

      if (this.isWide()) {
        Row({ space: 16 }) {
          Column({ space: 12 }) {
            ForEach(this.dayBlocks, (block: DayBlock) => {
              this.DayBlockCard(block)
            }, (block: DayBlock) => block.time)
          }
          .layoutWeight(5)

          Column({ space: 12 }) {
            this.HandwritingBoard()
          }
          .layoutWeight(6)
        }
        .width('100%')
        .alignItems(VerticalAlign.Top)
      } else {
        Column({ space: 12 }) {
          ForEach(this.dayBlocks, (block: DayBlock) => {
            this.DayBlockCard(block)
          }, (block: DayBlock) => block.time)
          this.HandwritingBoard()
        }
        .width('100%')
      }

      this.PaperToolDock()

      Column({ space: 8 }) {
        Text('设计重点')
          .fontSize(16)
          .fontWeight(FontWeight.Medium)
          .fontColor('#23352E')
        Text('日视图承担最重的手写任务，手机单栏、折叠屏和平板双栏；印章和便利贴都从底部抽屉进入。')
          .fontSize(13)
          .lineHeight(20)
          .fontColor('#6F6459')
      }
      .width('100%')
      .padding(16)
      .backgroundColor('#EDE4D4')
      .borderRadius(24)
    }
    .width('100%')
    .padding(20)
    .backgroundColor('#FFFFFF')
    .borderRadius(32)
  }

  @Builder
  private NoteCard(note: NoteDraft) {
    Column({ space: 8 }) {
      Row() {
        Text(note.title)
          .fontSize(16)
          .fontWeight(FontWeight.Medium)
          .fontColor('#2A2C23')
        Blank()
        Text(note.meta)
          .fontSize(10)
          .fontColor('#6C5A46')
      }
      .width('100%')

      Text(note.body)
        .fontSize(13)
        .lineHeight(20)
        .fontColor('#4F493E')
    }
    .width('100%')
    .padding(16)
    .backgroundColor(note.tint)
    .borderRadius(24)
  }

  @Builder
  private WidgetCard(widget: WidgetPreview) {
    Column({ space: 10 }) {
      Row() {
        Text(widget.size)
          .fontSize(12)
          .fontColor(widget.accent)
        Blank()
        this.Tag('桌面小组件', '#E7EFE9', '#2C5A4A')
      }
      .width('100%')

      Text(widget.title)
        .fontSize(18)
        .fontWeight(FontWeight.Bold)
        .fontColor('#23352E')
      Text(widget.detail)
        .fontSize(13)
        .lineHeight(20)
        .fontColor('#6F6459')
    }
    .width('100%')
    .padding(18)
    .backgroundColor('#FFF9EF')
    .borderRadius(24)
    .border({ width: 1, color: widget.accent })
  }

  @Builder
  private NotesScene() {
    Column({ space: 16 }) {
      this.ScreenTitle('便签与桌面小组件', '只做需求内的便签、印章、本地图片和桌面固定能力。', '便签 / 小组件')

      if (this.isTablet()) {
        Row({ space: 16 }) {
          Column({ space: 12 }) {
            ForEach(this.notes, (note: NoteDraft) => {
              this.NoteCard(note)
            }, (note: NoteDraft) => note.title)

            Column({ space: 8 }) {
              Text('本地图片入口')
                .fontSize(16)
                .fontWeight(FontWeight.Medium)
                .fontColor('#23352E')
              Text('这里后续接图片选择器，用来代替印章或做手帐封面素材。')
                .fontSize(13)
                .lineHeight(20)
                .fontColor('#6F6459')
            }
            .width('100%')
            .padding(16)
            .backgroundColor('#EDE4D4')
            .borderRadius(24)
          }
          .layoutWeight(6)

          Column({ space: 12 }) {
            ForEach(this.widgets, (widget: WidgetPreview) => {
              this.WidgetCard(widget)
            }, (widget: WidgetPreview) => widget.size)
          }
          .layoutWeight(5)
        }
        .width('100%')
        .alignItems(VerticalAlign.Top)
      } else {
        Column({ space: 12 }) {
          ForEach(this.notes, (note: NoteDraft) => {
            this.NoteCard(note)
          }, (note: NoteDraft) => note.title)
          ForEach(this.widgets, (widget: WidgetPreview) => {
            this.WidgetCard(widget)
          }, (widget: WidgetPreview) => widget.size)
        }
        .width('100%')
      }
    }
    .width('100%')
    .padding(20)
    .backgroundColor('#FBF7EF')
    .borderRadius(32)
  }

  @Builder
  private CurrentScene() {
    if (this.currentScreen === '年') {
      this.YearScene()
    } else if (this.currentScreen === '月') {
      this.MonthScene()
    } else if (this.currentScreen === '周') {
      this.WeekScene()
    } else if (this.currentScreen === '日') {
      this.DayScene()
    } else {
      this.NotesScene()
    }
  }

  @Builder
  private FooterStrip() {
    if (this.layoutMode === 'phone') {
      Column({ space: 8 }) {
        Row({ space: 8 }) {
          this.Tag('手机单栏', '#E7EFE9', '#2C5A4A')
          this.Tag('折叠屏双栏', '#F7EFD8', '#8B6520')
        }
        Row({ space: 8 }) {
          this.Tag('平板宽画布', '#F2E1DD', '#9B5E4D')
        }
      }
      .width('100%')
    } else {
      Row({ space: 8 }) {
        this.Tag('手机单栏', '#E7EFE9', '#2C5A4A')
        this.Tag('折叠屏双栏', '#F7EFD8', '#8B6520')
        this.Tag('平板宽画布', '#F2E1DD', '#9B5E4D')
      }
      .width('100%')
    }
  }

  build() {
    Column() {
      Scroll() {
        Column({ space: 18 }) {
          this.TopBar()
          this.CurrentScene()
          this.FooterStrip()
        }
        .width('100%')
        .padding({ left: 16, right: 16, top: 18, bottom: 24 })
        .alignItems(HorizontalAlign.Start)
      }
      .scrollBar(BarState.Off)
      .width('100%')
      .height('100%')
    }
    .width('100%')
    .height('100%')
    .backgroundColor('#F3E9D8')
    .onAreaChange((_oldValue, newValue) => {
      if (Number(newValue.width) >= 980) {
        this.layoutMode = 'tablet';
      } else if (Number(newValue.width) >= 720) {
        this.layoutMode = 'fold';
      } else {
        this.layoutMode = 'phone';
      }
    })
  }
}
