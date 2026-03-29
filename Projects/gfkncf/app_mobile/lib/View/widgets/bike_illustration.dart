import 'package:flutter/material.dart';

class BikeIllustration extends StatelessWidget {
  const BikeIllustration({
    super.key,
    required this.primaryColor,
    required this.accentColor,
    required this.title,
    required this.subtitle,
    this.tags = const <String>[],
    this.height = 260,
  });

  final Color primaryColor;
  final Color accentColor;
  final String title;
  final String subtitle;
  final List<String> tags;
  final double height;

  @override
  Widget build(BuildContext context) {
    final textTheme = Theme.of(context).textTheme;

    return Container(
      height: height,
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(30),
        gradient: LinearGradient(
          begin: Alignment.topLeft,
          end: Alignment.bottomRight,
          colors: [
            Colors.white,
            accentColor.withValues(alpha: 0.08),
            primaryColor.withValues(alpha: 0.20),
          ],
        ),
      ),
      child: Stack(
        children: [
          Positioned.fill(
            child: CustomPaint(
              painter: _BikePainter(
                primaryColor: primaryColor,
                accentColor: accentColor,
              ),
            ),
          ),
          Positioned(
            top: 20,
            left: 20,
            right: 20,
            child: Row(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        title,
                        style: textTheme.headlineMedium?.copyWith(
                          color: const Color(0xFF111827),
                        ),
                      ),
                      const SizedBox(height: 6),
                      Text(subtitle, style: textTheme.bodyMedium),
                    ],
                  ),
                ),
                if (tags.isNotEmpty)
                  Wrap(
                    spacing: 8,
                    runSpacing: 8,
                    alignment: WrapAlignment.end,
                    children: tags
                        .take(3)
                        .map(
                          (tag) => Container(
                            padding: const EdgeInsets.symmetric(
                              horizontal: 12,
                              vertical: 6,
                            ),
                            decoration: BoxDecoration(
                              color: Colors.white.withValues(alpha: 0.88),
                              borderRadius: BorderRadius.circular(999),
                              border: Border.all(
                                color: Colors.black.withValues(alpha: 0.06),
                              ),
                            ),
                            child: Text(
                              tag,
                              style: textTheme.labelLarge?.copyWith(
                                fontSize: 11,
                              ),
                            ),
                          ),
                        )
                        .toList(),
                  ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

class _BikePainter extends CustomPainter {
  _BikePainter({required this.primaryColor, required this.accentColor});

  final Color primaryColor;
  final Color accentColor;

  @override
  void paint(Canvas canvas, Size size) {
    final wheelRadius = size.height * 0.18;
    final rear = Offset(size.width * 0.23, size.height * 0.72);
    final front = Offset(size.width * 0.77, size.height * 0.72);
    final bottomBracket = Offset(size.width * 0.50, size.height * 0.66);
    final seatTop = Offset(size.width * 0.41, size.height * 0.40);
    final headTop = Offset(size.width * 0.67, size.height * 0.39);
    final headBottom = Offset(size.width * 0.63, size.height * 0.56);

    final wheelGlow = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 16
      ..color = accentColor.withValues(alpha: 0.08);
    final wheelPaint = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 7
      ..color = primaryColor.withValues(alpha: 0.72);
    final tirePaint = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 3
      ..color = Colors.white.withValues(alpha: 0.95);
    final framePaint = Paint()
      ..style = PaintingStyle.stroke
      ..strokeCap = StrokeCap.round
      ..strokeJoin = StrokeJoin.round
      ..strokeWidth = 9
      ..color = primaryColor;
    final accentPaint = Paint()
      ..style = PaintingStyle.stroke
      ..strokeCap = StrokeCap.round
      ..strokeJoin = StrokeJoin.round
      ..strokeWidth = 4
      ..color = accentColor;

    canvas.drawCircle(rear, wheelRadius + 6, wheelGlow);
    canvas.drawCircle(front, wheelRadius + 6, wheelGlow);
    canvas.drawCircle(rear, wheelRadius, wheelPaint);
    canvas.drawCircle(front, wheelRadius, wheelPaint);
    canvas.drawCircle(rear, wheelRadius - 12, tirePaint);
    canvas.drawCircle(front, wheelRadius - 12, tirePaint);

    final framePath = Path()
      ..moveTo(rear.dx, rear.dy)
      ..lineTo(bottomBracket.dx, bottomBracket.dy)
      ..lineTo(headBottom.dx, headBottom.dy)
      ..lineTo(headTop.dx, headTop.dy)
      ..lineTo(seatTop.dx, seatTop.dy)
      ..lineTo(rear.dx, rear.dy)
      ..moveTo(seatTop.dx, seatTop.dy)
      ..lineTo(bottomBracket.dx, bottomBracket.dy)
      ..moveTo(seatTop.dx, seatTop.dy)
      ..lineTo(headBottom.dx, headBottom.dy)
      ..moveTo(headBottom.dx, headBottom.dy)
      ..lineTo(front.dx, front.dy)
      ..moveTo(seatTop.dx - 8, seatTop.dy - 26)
      ..lineTo(seatTop.dx, seatTop.dy + 6)
      ..moveTo(seatTop.dx - 40, seatTop.dy - 34)
      ..lineTo(seatTop.dx + 12, seatTop.dy - 34)
      ..moveTo(headTop.dx - 8, headTop.dy - 8)
      ..lineTo(headTop.dx + 36, headTop.dy - 24)
      ..moveTo(headTop.dx + 36, headTop.dy - 24)
      ..lineTo(headTop.dx + 64, headTop.dy - 18);
    canvas.drawPath(framePath, framePaint);

    final accentPath = Path()
      ..moveTo(bottomBracket.dx, bottomBracket.dy)
      ..lineTo(headBottom.dx, headBottom.dy)
      ..moveTo(seatTop.dx, seatTop.dy)
      ..lineTo(headTop.dx, headTop.dy)
      ..moveTo(rear.dx + 20, rear.dy - 14)
      ..lineTo(bottomBracket.dx - 14, bottomBracket.dy - 10)
      ..moveTo(headBottom.dx + 10, headBottom.dy + 10)
      ..lineTo(front.dx - 18, front.dy - 20);
    canvas.drawPath(accentPath, accentPaint);

    final hubPaint = Paint()..color = accentColor;
    canvas.drawCircle(rear, 7, hubPaint);
    canvas.drawCircle(front, 7, hubPaint);
    canvas.drawCircle(bottomBracket, 9, hubPaint);

    final chainringPaint = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 4
      ..color = accentColor.withValues(alpha: 0.85);
    canvas.drawCircle(bottomBracket, 20, chainringPaint);
  }

  @override
  bool shouldRepaint(covariant _BikePainter oldDelegate) {
    return oldDelegate.primaryColor != primaryColor ||
        oldDelegate.accentColor != accentColor;
  }
}
