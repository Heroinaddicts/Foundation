import 'package:app_mobile/Core/Api/app_models.dart';

abstract class RideSpecApiInterface {
  Future<HomeFeed> fetchHomeFeed();
  Future<ConfiguratorBootstrap> fetchConfigurator();
  Future<List<GarageBuild>> fetchGarageBuilds();
  Future<List<OrderSummary>> fetchOrders();
  Future<ProfileSnapshot> fetchProfile();
}
