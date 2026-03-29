import 'package:app_mobile/Core/Api/app_models.dart';

abstract class OrdersServiceInterface {
  Future<List<OrderSummary>> loadOrders();
}
