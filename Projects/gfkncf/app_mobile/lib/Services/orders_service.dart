import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Core/Api/ridespec_api_interface.dart';
import 'package:app_mobile/Services/Interface/orders_service_interface.dart';

class OrdersService implements OrdersServiceInterface {
  OrdersService({required RideSpecApiInterface api}) : _api = api;

  final RideSpecApiInterface _api;

  @override
  Future<List<OrderSummary>> loadOrders() => _api.fetchOrders();
}
