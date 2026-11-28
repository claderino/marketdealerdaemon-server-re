-- ===========================================================
-- Title		:	usp_LoadSaleList
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-19
-- Description	:	ÁøÇà ÇÒ ÆÇ¸Å Á¤º¸¸¦ Á¶È¸
-- ===========================================================
CREATE PROCEDURE dbo.usp_LoadSaleList
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;

	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		BEGIN
			SELECT	Sale.SaleID,
					Sale.PawnID,
					Sale.SaleType,
					Sale.SellerWID,
					Sale.SellerPCID,
					Sale.SellerAccountID,
					Sale.SellerWorldName,
					Sale.SellerName,
					Sale.SalePrice,
					Sale.UnitPrice,
					Sale.BidUnitPrice,
					Sale.TopBidID,
					Sale.TopBidderPawnID,
					Sale.TopBidderWID,
					Sale.TopBidderPCID,
					Sale.TopBidderName,
					Sale.TopBidPrice,
					Sale.SaleStatus,
					Sale.SaleExpirationTime,
					Item.CommonCategory,
					Item.FirstCategory,
					Item.SecondCategory,
					Item.ThirdCategory,
					Item.ItemType,
					Item.InstanceID,
					Item.DataID,
					Item.[Level],
					Item.[Exp],
					Item.Amount,
					Item.Grade,
					Item.EquipLevel,
					Item.ItemXmlData
			FROM	(
						SELECT	SaleID,
								PawnID,
								SaleType,
								SellerWID,
								SellerPCID,
								SellerAccountID,
								SellerWorldName,
								SellerName,
								SalePrice,
								UnitPrice,
								BidUnitPrice,
								TopBidID,
								TopBidderPawnID,
								TopBidderWID,
								TopBidderPCID,
								TopBidderName,
								TopBidPrice,
								SaleStatus,
								SaleExpirationTime
						FROM	dbo.Sale
						WHERE	SaleStatus IN (1, 2)	-- ¿¹¾à Áß, ÆÇ¸Å Áß
					)	Sale
					LEFT OUTER LOOP JOIN
					(
						SELECT	SaleID,
								CommonCategory,
								FirstCategory,
								SecondCategory,
								ThirdCategory,
								ItemType,
								InstanceID,
								DataID,
								[Level],
								[Exp],
								Amount,
								Grade,
								EquipLevel,
								CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
						FROM	dbo.SaleItem
					)	Item
					ON	Item.SaleID	= Sale.SaleID;
		END
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
