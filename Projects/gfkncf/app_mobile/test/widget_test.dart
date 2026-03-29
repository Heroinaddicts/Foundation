import 'package:app_mobile/Services/service_bundle.dart';
import 'package:app_mobile/View/app/ridespec_app.dart';
import 'package:flutter_test/flutter_test.dart';

void main() {
  testWidgets('RideSpec app shell renders bottom navigation', (tester) async {
    await tester.pumpWidget(
      RideSpecApp(services: RideSpecServiceBundle.mock()),
    );
    await tester.pumpAndSettle();

    expect(find.text('首页'), findsOneWidget);
    expect(find.text('配置器'), findsOneWidget);
    expect(find.text('车库'), findsOneWidget);
    expect(find.text('订单'), findsOneWidget);
    expect(find.text('我的'), findsOneWidget);
  });
}
